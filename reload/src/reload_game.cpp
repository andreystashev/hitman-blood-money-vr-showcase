#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include "MinHook.h"
#include "reload_game.hpp"
#include "../../src/gameplay_camera.hpp"
#include "reload_profiles.hpp"
#include "../../interaction/src/item_policy.hpp"
#include "weapon_parts.hpp"
#include "../../hands/src/hands_weapon_grip.hpp"
#include "../../src/profile.hpp"
#include "../../src/camera_anchor.hpp"

static_assert(sizeof(void*) == 4, "Blood Money reload adapter requires x86");
namespace ReloadGame { namespace {
constexpr uintptr_t kFrame = 0x1ED820, kReload = 0x1FBBB0, kChamber = 0x11CF60;
constexpr uintptr_t kData = 0x42083C, kSys = 0x420820, kRefBuffer = 0x4BA0C0;
constexpr unsigned char frameSig[]{0xD9,0x81,0xAC,0x0F,0,0,0xD8,0x1D,0x74,0x29,0x75,0,0xDF,0xE0};
constexpr unsigned char reloadSig[]{0xA1,0x3C,8,0x82,0,0x53,0x56,0x8B,0xF1,0x8B,0x88,0x48,0x0A,0,0,0x85,0xC9,0x57};
constexpr unsigned char chamberSig[]{0x53,0x56,0x8B,0xF1,0x8B,6,0x57,0xFF,0x90,0xC4,4,0,0,0x8B,0x7C,0x24,0x10};
constexpr unsigned char refSig[]{0xA1,0xC0,0xA0,0x8B,0,0x85,0xC0,0x75,1};
constexpr unsigned char setCountSig[]{0x8B,0x44,0x24,4,0x89,0x81,0x94,0,0,0,0xC2,4,0};
constexpr unsigned char setChamberSig[]{0x56,0x8B,0xF1,0x8B,6,0xFF,0x90,0xF0,2,0,0,0x85,0xC0,0x74,0x13};
constexpr unsigned char capacitySig[]{0x56,0x8B,0xF1,0x8B,0x46,0x50,0x85,0xC0,0x74,0x24,0x8B,6,0xFF,0x90,0xE4,2,0,0};
constexpr unsigned char reserveSig[]{0xA1,0x20,8,0x82,0,0x53,0x8B,0xD9,0x8B,0x88,0xB8,0,0,0};
constexpr unsigned char setReserveSig[]{0x53,0x8B,0x5C,0x24,0x0C,0x85,0xDB,0x57,0x8B,0xF9,0x7D,2,0x33,0xDB,0x56,0x8B,0x74,0x24,0x10};
constexpr unsigned char itemRootSig[]{0x8B,1,0xFF,0xA0,0x54,2,0,0};
constexpr unsigned char geomMatSig[]{0x8B,0x49,4,0xE9,0xE8,0xB5,0xF4,0xFF};
constexpr unsigned char geomRootSig[]{0x8B,0x49,4,0xE9,0xA8,0xCB,0xF4,0xFF};
constexpr unsigned char boneSig[]{0xB8,0,0x30,0,0,0xE8,0x26,0x95,0x2B,0,0x53,0x8B,0xD9,0x0F,0xB7,0x43,0x10};
constexpr unsigned char typeSig[]{0x8B,0x81,0x60,1,0,0,0xC3};
constexpr unsigned char hideSig[]{0x8B,0x54,0x24,8,0x8B,0x41,4,0x8B,0x89,0x84,0,0,0,0x52};
using FrameNative = void (__thiscall*)(void*);
using ActionNative = void (__thiscall*)(void*, void*);
using Resolve = void* (__cdecl*)(std::uint32_t);
using CountNative = int (__thiscall*)(void*);
using ReserveNative = int (__thiscall*)(void*,void*);
using SetCountNative = void (__thiscall*)(void*,int);
using SetReserveNative = void (__thiscall*)(void*,void*,int);
using SetChamberNative = void (__thiscall*)(void*,bool);
using MatNative = void (__thiscall*)(void*,float*,float*);
using BoneNative = bool (__thiscall*)(void*,float*,float*,unsigned int,void*,void*);
using HideNative = void (__thiscall*)(void*,unsigned int,bool);
FrameNative originalFrame{};
ActionNative originalReload{}, originalChamber{};
uintptr_t executable{};
FrameFn producer{}; CommitFn completion{}; void* producerUser{};
KnownMagazineFn knownMagazine{};
RecycleFn recycleCartridges{};
std::atomic<PlayerTick::Callback> handsTick{nullptr};
std::atomic<bool> installed{false}, enabled{false}, managed{false};
std::atomic<bool> testMagazineSupply{false};
std::atomic<bool> autoReload{true};
SRWLOCK manualReloadLock=SRWLOCK_INIT;
struct ManualReloadRequest {
    uintptr_t player=0,data=0,refPool=0;
    std::uint32_t ref=0,tick=0;
} manualReload;
std::atomic<unsigned long> frames{0}, playerFrames{0}, rejected{0}, committed{0};
std::atomic<unsigned long> blockedReload{0}, blockedChamber{0}, shots{0}, gameThread{0};
std::atomic<uintptr_t> lastPlayer{0}, lastWeapon{0};
std::atomic<std::uint64_t> reportedGeneration{0};
std::atomic<unsigned long> enableEpoch{0};
// Native state is accessed only on one verified player thread. Other callers
// never read this state and always take the original path.
thread_local bool inFrame = false;
uintptr_t currentPlayer{}, currentWeapon{}, currentData{};
std::uint32_t currentRef{};
unsigned long lastEnableEpoch{};
struct HiddenMagazine {uintptr_t weapon=0;std::uint32_t ref=0;};
HiddenMagazine hiddenMagazines[2]{};
struct DualRelease {
    std::uintptr_t data=0,player=0,weapon=0;
    std::uint32_t ref=0;
    int hand=-1;
    DWORD tick=0;
};
DualRelease dualRelease{};
bool magazinePresent=true;
std::uint64_t generation{}, lastCommand{};
int previousCount{};
bool previousCountValid{};
Context lastVerified{};

bool Read(uintptr_t address, void* output, SIZE_T size) {
    if (!address || !output || !size || address + size < address) return false;
    SIZE_T copied{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address), output, size, &copied) && copied == size;
}
template<class T> bool Read(uintptr_t address, T& output) { return Read(address,&output,sizeof(output)); }
bool Writable(uintptr_t address, SIZE_T size) {
    MEMORY_BASIC_INFORMATION page{};
    if (!address || address+size < address || !VirtualQuery(reinterpret_cast<void*>(address),&page,sizeof(page)) ||
        page.State != MEM_COMMIT || (page.Protect & (PAGE_GUARD|PAGE_NOACCESS))) return false;
    const DWORD protection = page.Protect & 0xFF;
    return (protection == PAGE_READWRITE || protection == PAGE_WRITECOPY ||
            protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY) &&
        address+size <= reinterpret_cast<uintptr_t>(page.BaseAddress)+page.RegionSize;
}
bool Signature(uintptr_t address,const unsigned char* expected,SIZE_T size) {
    unsigned char bytes[32]{};
    return size <= sizeof(bytes) && Read(address,bytes,size) && GameSignature::MatchAddress(address,bytes,expected,size);
}
template<SIZE_T N> bool Signature(uintptr_t rva,const unsigned char (&bytes)[N]) {
    return Signature(GameAddress::At(executable,rva),bytes,N);
}
bool ImageVtable(uintptr_t object,uintptr_t offset,uintptr_t expectedRva) {
    uintptr_t table{},entry{};
    return Read(object,table) && table >= GameAddress::At(executable,0x350000) && table < GameAddress::At(executable,0x430000) &&
        Read(table+offset,entry) && entry == GameAddress::At(executable,expectedRva);
}
bool Geom(uintptr_t object) {
    uintptr_t base{}; unsigned long control{};
    return object && Read(object+4,base) && base && Read(base+0x3C,control);
}
uintptr_t ResolveRef(std::uint32_t ref) {
    uintptr_t buffer{};
    if (!ref || !Read(GameAddress::At(executable,kRefBuffer),buffer) || !buffer) return 0;
    return reinterpret_cast<uintptr_t>(reinterpret_cast<Resolve>(GameAddress::At(executable,0xE5BE0))(ref));
}
Availability Gameplay(uintptr_t data,uintptr_t player) {
#if !defined(RELOAD_GAME_TEST)
    DWORD foreground{}; GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    if (foreground != GetCurrentProcessId()) return Availability::NotFocused;
#endif
    uintptr_t menu{},gui{},sys{},engine{},modifier{},ragdoll{};
    unsigned long windows{}; unsigned char paused{},cutscene{},ragdollActive{};
    if (!Read(GameAddress::At(executable,kSys),sys) || !sys || !Read(sys+GameLayout::SystemEngineOffset(),engine) || !engine ||
        !Read(engine+0xBC,paused)) return Availability::InvalidRuntime;
    if (paused) return Availability::GamePaused;
    if (!Read(data+0xA1C,menu) || !menu || !Read(menu+4,gui) || !gui ||
        !Read(gui+0x31C,windows)) return Availability::InvalidRuntime;
    if (windows) return Availability::Menu;
    if (!Read(player+0x88,cutscene)) return Availability::InvalidRuntime;
    if (cutscene) return Availability::Cutscene;
    if(!GameplayCamera::Allowed(executable,data,player,[](uintptr_t address,auto& value){return Read(address,value);}))return Availability::Cutscene;
    if (!Read(player+0x84,modifier) || !modifier || !Read(modifier+0x308,ragdoll) ||
        (ragdoll && !Read(ragdoll+0x21B,ragdollActive))) return Availability::InvalidRuntime;
    return ragdollActive ? Availability::Ragdoll : Availability::Ready;
}
bool Unscripted(uintptr_t player) {
    uintptr_t data=0;
    if(!Read(GameAddress::At(executable,kData),data)||!GameplayCamera::Allowed(executable,data,player,[](uintptr_t address,auto& value){return Read(address,value);}))return false;
    unsigned char cutscene{},active{}; uintptr_t modifier{},ragdoll{};
    return Read(player+0x88,cutscene) && !cutscene && Read(player+0x84,modifier) && modifier &&
        Read(modifier+0x308,ragdoll) && (!ragdoll || (Read(ragdoll+0x21B,active) && !active));
}
bool Finite(const float* values,int count) {
    for (int i=0;i<count;++i) if (!std::isfinite(values[i])) return false;
    return true;
}
bool TransformValid(const Transform& pose) {
    if (!Finite(pose.basis,9) || !Finite(pose.position,3)) return false;
    for (int row=0;row<3;++row) {
        float length{}; for (int a=0;a<3;++a) length += pose.basis[row*3+a]*pose.basis[row*3+a];
        if (std::fabs(length-1)>0.015f) return false;
        for (int other=0;other<row;++other) {
            float dot{}; for (int a=0;a<3;++a) dot += pose.basis[row*3+a]*pose.basis[other*3+a];
            if (std::fabs(dot)>0.015f) return false;
        }
    }
    return true;
}
void Vector(const float* v,const float* mat,float* out) {
    float result[3]{};
    for (int a=0;a<3;++a) result[a]=v[0]*mat[6+a]+v[1]*mat[3+a]+v[2]*mat[a];
    std::memcpy(out,result,sizeof(result));
}
Transform Compose(const Transform& child,const Transform& parent) {
    Transform result{};
    if (!child.valid || !parent.valid) return result;
    Vector(child.position,parent.basis,result.position);
    for (int a=0;a<3;++a) result.position[a]+=parent.position[a];
    for (int row=0;row<3;++row) Vector(child.basis+row*3,parent.basis,result.basis+row*3);
    result.valid=TransformValid(result); return result;
}
Transform Matrix(uintptr_t object,uintptr_t routine) {
    Transform result{};
    if (!Geom(object)) return result;
    reinterpret_cast<MatNative>(GameAddress::At(executable,routine))(reinterpret_cast<void*>(object),result.basis,result.position);
    result.valid=TransformValid(result); return result;
}
bool ModelBones(uintptr_t model,unsigned int index,uintptr_t& bones) {
    int count{};
    return model && Read(model+0x1FC,count) && count>1 && count<=256 &&
        index<static_cast<unsigned>(count) && Read(model+0x294,bones) && bones;
}
Transform CumulativeBone(uintptr_t model,unsigned int index) {
    // ModelSpaceBones (58BBC0) writes 48-byte cumulative basis/position pairs.
    // HandsFinalPose consumes the same data, without primitive grip conversion.
    Transform result{}; uintptr_t bones{};
    if (!ModelBones(model,index,bones) || !Read(bones+index*0x30,result.basis,sizeof(result.basis)) ||
        !Read(bones+index*0x30+0x24,result.position,sizeof(result.position))) return result;
    result.valid=TransformValid(result); return result;
}
Transform BonePose(uintptr_t linkObject,unsigned int index) {
    Transform result{};
    uintptr_t model{},modifier{},base{},bones{},prim{}; unsigned short count{};
    // This is the same native accessor used by original weapon clip effects.
    // Its pLnkObj argument is a ZLNKOBJ (46F128 reads +4 BaseGeom). Animation
    // Model is a separate object at linkObject+6C and owns count/live bones.
    if (!index || index>=256 || !Geom(linkObject) || !Read(linkObject+0x84,modifier) || !modifier ||
        !Read(modifier+0x10,count) || index>count || !Read(linkObject+0x6C,model) ||
        !ModelBones(model,index,bones) || !Read(linkObject+4,base) || !Read(base+0x68,prim) || !prim) return result;
    uintptr_t primitiveControl{},primitiveInterface{};
    if (!Read(GameAddress::At(executable,0x4ACA30),primitiveControl) || !primitiveControl ||
        !Read(primitiveControl+0x18,primitiveInterface) || !primitiveInterface) return result;
    if (!reinterpret_cast<BoneNative>(GameAddress::At(executable,0x6F0F0))(reinterpret_cast<void*>(modifier),
            result.basis,result.position,index,reinterpret_cast<void*>(linkObject),nullptr)) return {};
    result.valid=TransformValid(result); return result;
}
void Geometry(Context& next) {
    Transform itemParent=Matrix(next.weapon,0x111210);
    next.weaponWorld=itemParent; // Standard firearms may have no custom animated ground.
    next.weaponGeometry=next.weapon;
    uintptr_t ground{};
    if (Read(next.weapon+0x124,ground) && ground) {
        next.weaponGeometry=ground;
        Transform model=Matrix(ground,0xE5E40);
        next.weaponLocal=model;
        const auto attached=Compose(model,itemParent);
        if(attached.valid)next.weaponWorld=attached;
        int clipIndex{};
        if (Read(next.weapon+0x10C,clipIndex) && clipIndex>0)
            next.clipWorld=Compose(BonePose(ground,static_cast<unsigned>(clipIndex)),next.weaponWorld);
    }
    // Same signed authored muzzle axis as controller aiming. Locators and
    // charging-handle bone axes are not universal (SG552 points along X).
    uintptr_t table=0,fire=0,mainGetter=0;
    if(Read(next.weapon,table)&&Read(table+182*4,fire)&&Read(table+154*4,mainGetter)&&
       fire>executable&&fire<GameAddress::At(executable,0x340000)&&mainGetter>executable&&mainGetter<GameAddress::At(executable,0x340000)){
        using MainFn=void*(__thiscall*)(void*);
        const auto main=reinterpret_cast<uintptr_t>(reinterpret_cast<MainFn>(mainGetter)(reinterpret_cast<void*>(next.weapon)));
        const auto grip=Matrix(main,0xE5E40);Transform muzzle{};float forward[3]{},up[3]{};
        reinterpret_cast<MatNative>(fire)(reinterpret_cast<void*>(next.weapon),muzzle.basis,muzzle.position);
        if(grip.valid&&HandsWeaponGrip::BarrelAxes(muzzle.basis,muzzle.position,grip.basis,grip.position,forward,up)){
            for(unsigned c=0;c<3;++c){next.barrelLocal[c]=0;
                if(next.weaponLocal.valid)for(unsigned a=0;a<3;++a)next.barrelLocal[c]+=forward[a]*next.weaponLocal.basis[(2-c)*3+a];
                else next.barrelLocal[c]=forward[c];}
            next.barrelValid=true;
        }
    }
    // Legacy slide geometry is optional. Never treat a missing slide as proof
    // the current pistol is unsupported, or invent a native bone address.
    std::uint32_t slideRef{};
    if (Read(next.weapon+0xD0,slideRef)) next.slideWorld=Matrix(ResolveRef(slideRef),0xE6990);
    uintptr_t model{},lookup{};
    // Native 5ECA97/5ECAB5 and the actor renderer 475481 read Model* at +6C;
    // +298 belongs to the actor's aim target, not its model pointer.
    if (!Read(next.player+0x6C,model) || !model || !Read(model+0xC,lookup) || !lookup) return;
    // This hook runs before the render-time skeleton solve. Bone zero may
    // still be a model-local animation buffer (often the origin), unlike
    // HandsFinalPose. Resolve the actual BaseGeom parent chain instead.
    Transform actorWorld{};
    actorWorld.valid=ReadActorWorldRoot(next.player,[](uintptr_t at,auto& out){return Read(at,out);},actorWorld.basis,actorWorld.position,false)&&TransformValid(actorWorld);
    if(!actorWorld.valid)return;
    next.bodyWorld=actorWorld;
    if (next.bodyWorld.valid) for (int axis=0;axis<3;++axis) {
        next.bodyWorld.basis[axis]=-next.bodyWorld.basis[axis];
        next.bodyWorld.basis[6+axis]=-next.bodyWorld.basis[6+axis];
    }
    unsigned char head{},left{},right{};
    if (Read(lookup+5,head) && head>1) next.headWorld=Compose(CumulativeBone(model,head),actorWorld);
    if (Read(lookup+17,left) && left>1) next.wristWorld[0]=Compose(CumulativeBone(model,left),actorWorld);
    if (Read(lookup+23,right) && right>1) next.wristWorld[1]=Compose(CumulativeBone(model,right),actorWorld);
}
bool WeaponTemplate(std::uintptr_t weapon,int& type){
    std::uint32_t ref=0;
    if(!Read(weapon+0x50,ref)||!ref)return false;
    const auto object=ResolveRef(ref);
    return object&&ImageVtable(object,0x300,0x24D8D0)&&Read(object+0x160,type);
}
bool FirearmInSlot(std::uint32_t ref){
    int type=0;
    return ref&&WeaponTemplate(ResolveRef(ref),type)&&ItemPolicy::Firearm(type);
}
bool OppositeFirearm(std::uintptr_t player,unsigned hand){
    unsigned char active=0;std::uint32_t ref=0;
    const unsigned slot=hand?0x328:0x3A8;
    return !Read(player+slot+4,active)||(active&&(!Read(player+slot,ref)||FirearmInSlot(ref)));
}
bool Weapon(Context& next,int explicitHand=-1) {
    next.availability=Availability::InvalidWeapon;
    unsigned char rightActive{},leftActive{}; std::uint32_t ref{},leftRef{};
    if (!Read(next.player+0x3AC,rightActive) || !Read(next.player+0x3A8,ref) ||
        !Read(next.player+0x32C,leftActive) || !Read(next.player+0x328,leftRef)) return false;
    if ((!rightActive || !ref)&&(!leftActive||!leftRef)) { next.availability=Availability::NoRightWeapon; return false; }
    if(explicitHand<0){
        next.weaponHand=rightActive&&ref?1:0;
        if(rightActive&&ref&&leftActive&&leftRef){
            const bool rightGun=FirearmInSlot(ref),leftGun=FirearmInSlot(leftRef);
            if(rightGun&&leftGun){next.availability=Availability::DualWeapons;return false;}
            if(leftGun)next.weaponHand=0;
        }
    }else{
        if(!rightActive||!ref||!leftActive||!leftRef||ref==leftRef)return false;
        next.weaponHand=explicitHand;
    }
    if(!next.weaponHand)ref=leftRef;
    const uintptr_t weapon=ResolveRef(ref);
    if(!Geom(weapon)||!WeaponTemplate(weapon,next.weaponType))return false;
    // Original custom hardballer and its pickup variant share the verified
    // count/chamber/capacity ABI. Keep the same native-operation and ammo guards.
    if (!ReloadProfiles::ForType(next.weaponType,next.detachableUpgrade).supported) {
        next.availability=Availability::UnsupportedWeapon; return false;
    }
    if (!ImageVtable(weapon,0x2F0,0x10FA00) || !ImageVtable(weapon,0x2F4,0x2D1350) ||
        !ImageVtable(weapon,0x2EC,0x10FAE0) || !ImageVtable(weapon,0x2F8,0x10FA20) ||
        !ImageVtable(weapon,0x254,0x111220)) return false;
    unsigned char chamber{},reloading{},chambering{},infiniteReserve{},usesMagazine{}; int operation{},infiniteClip{};
    next.availability=Availability::InvalidAmmo;
    if (!Read(weapon+0x94,next.count) || !Read(weapon+0x98,chamber) || chamber>1 ||
        !Read(weapon+0xA1,reloading) || !Read(weapon+0xA2,chambering) || !Read(weapon+0xA8,operation) ||
        !Read(weapon+0xD8,usesMagazine)) return false;
    next.operation=operation;
    if (!usesMagazine || !ReloadProfiles::OperationSupported(next.weaponType,operation)) { next.availability=Availability::UnsupportedAmmo; return false; }
    uintptr_t sys{},engine{};
    next.availability=Availability::InvalidRuntime;
    if (!Read(GameAddress::At(executable,0x59BF28),infiniteClip) ||
        !Read(GameAddress::At(executable,kSys),sys) || !sys || !Read(sys+GameLayout::SystemEngineOffset(),engine) || !engine ||
        !Read(engine+0xB4,infiniteReserve)) return false;
    if (infiniteClip || infiniteReserve) { next.availability=Availability::UnsupportedAmmo; return false; }
    next.capacity=reinterpret_cast<CountNative>(GameAddress::At(executable,0x10FA20))(reinterpret_cast<void*>(weapon));
    next.reserve=reinterpret_cast<ReserveNative>(GameAddress::At(executable,0x1FD990))(reinterpret_cast<void*>(next.player),reinterpret_cast<void*>(weapon));
    next.availability=Availability::InvalidAmmo;
    // SP12's extended detachable box is an upgrade; the unmodified tube
    // and a side shell holder are still loaded one shell at a time.
    if(next.weaponType==7){uintptr_t ground=0;WeaponParts::Model active{};
        next.detachableUpgrade=Read(weapon+0x124,ground)&&ground&&WeaponParts::InspectWeapon(executable,weapon,ground,[](auto at,auto& value){return Read(at,value);},active);}
    const int extra=ReloadProfiles::ForType(next.weaponType,next.detachableUpgrade).mechanism==ReloadLogic::Mechanism::Magazine?1:0;
    if (next.capacity<1 || next.capacity>100 || next.count<0 || next.count>next.capacity+extra ||
        next.reserve<0 || next.reserve>10000) return false;
    // Native animation actions 12..15 cannot be claimed half-way through.
    uintptr_t actionManager{},action{}; int actionId{};
    // CurrentLnkActionId native 50C290: player+17C -> manager+4 -> action+4.
    if (!Read(next.player+0x17C,actionManager)) { next.availability=Availability::InvalidRuntime; return false; }
    if (actionManager && (!Read(actionManager+4,action) ||
        (action && (!Read(action+4,actionId) || actionId!=0)))) next.busy=true;
    next.busy=next.busy || reloading || chambering;
    next.weapon=weapon; next.weaponRef=ref; next.weaponId=ref;
    next.chamber=chamber!=0; next.supported=true;
    next.availability=next.busy ? Availability::Busy : Availability::Ready;
    if(explicitHand<0||next.dualMagazineEject)Geometry(next);
    WeaponParts::Model installedPart{};
    if(next.dualMagazineEject&&(next.weaponGeometry==next.weapon||
       !WeaponParts::InspectWeapon(executable,next.weapon,next.weaponGeometry,[](auto at,auto& value){return Read(at,value);},installedPart))){
        // One slot can lack its independent clip mesh in dual carry. A
        // matching, equally sized magazine can supply a standalone clone.
        // Keep the receiving weapon's identity and ammunition authoritative.
        std::uint32_t donorRef=0;int donorType=0;std::uintptr_t ground=0;
        if(Read(next.player+(next.weaponHand?0x328:0x3A8),donorRef)&&donorRef&&donorRef!=ref){
            const auto donor=ResolveRef(donorRef);
            if(Geom(donor)&&WeaponTemplate(donor,donorType)&&ReloadProfiles::SameMagazine(next.weaponType,donorType)&&
               ImageVtable(donor,0x2F8,0x10FA20)&&next.capacity==
                   reinterpret_cast<CountNative>(GameAddress::At(executable,0x10FA20))(reinterpret_cast<void*>(donor))&&
               Read(donor+0x124,ground)&&Geom(ground)){
                next.magazineDonorRef=donorRef;next.magazineDonor=donor;next.magazineDonorGeometry=ground;
            }
        }
    }
    return true;
}
void Invalidate(uintptr_t data,uintptr_t player,uintptr_t weapon,std::uint32_t ref) {
    AcquireSRWLockExclusive(&manualReloadLock);
    if(manualReload.player){
        bool held=false;uintptr_t pool=0;
        for(const auto slot:{0x328u,0x3A8u}){
            std::uint32_t current=0;
            if(Read(player+slot,current)&&current==manualReload.ref)held=true;
        }
        if(!held||manualReload.player!=player||manualReload.data!=data||GetTickCount()-manualReload.tick>1000||
           !Read(GameAddress::At(executable,kRefBuffer),pool)||pool!=manualReload.refPool)manualReload={};
    }
    ReleaseSRWLockExclusive(&manualReloadLock);
    const auto epoch=enableEpoch.load();
    if (data!=currentData || player!=currentPlayer || weapon!=currentWeapon || ref!=currentRef || epoch!=lastEnableEpoch) {
        ++generation; managed=false; lastCommand=0; previousCountValid=false;
    }
    currentData=data; currentPlayer=player; currentWeapon=weapon; currentRef=ref;
    lastEnableEpoch=epoch;
    lastPlayer=player; lastWeapon=weapon; reportedGeneration=generation;
}
bool PausedIdentity(uintptr_t data,uintptr_t player,Context& next) {
    if (!enabled.load() || data!=currentData || player!=currentPlayer || !lastVerified.supported || !Unscripted(player) ||
        lastVerified.weapon!=currentWeapon || lastVerified.weaponRef!=currentRef) return false;
    unsigned char right{},chamber{}; std::uint32_t ref{}; int count{};
    if (!Read(player+(lastVerified.weaponHand?0x3AC:0x32C),right) || !right || OppositeFirearm(player,lastVerified.weaponHand) ||
        !Read(player+(lastVerified.weaponHand?0x3A8:0x328),ref) || ref!=currentRef || ResolveRef(ref)!=currentWeapon ||
        !Read(currentWeapon+0x94,count) || !Read(currentWeapon+0x98,chamber) || chamber>1 ||
        count<0 || count>lastVerified.capacity+
            (ReloadProfiles::ForType(lastVerified.weaponType,lastVerified.detachableUpgrade).mechanism==ReloadLogic::Mechanism::Magazine?1:0)) return false;
    // Preserve ownership through a menu/focus pause without invoking engine
    // geometry/getter/mutator methods. The last reserve is refreshed on resume.
    const auto tick=next.gameFrame; const auto thread=next.gameThread; const auto reason=next.availability;
    next=lastVerified; next.gameplay=false; next.count=count; next.chamber=chamber!=0;
    next.gameFrame=tick; next.gameThread=thread; next.observedShots=0;
    next.availability=reason;
    return true;
}
bool HideMagazine(uintptr_t weapon,bool hidden) {
    uintptr_t ground{},model{},modifier{},bones{}; int index{};
    if (!Geom(weapon) || !Read(weapon+0x124,ground) || !Geom(ground) ||
        !Read(weapon+0x10C,index) || !Read(ground+0x6C,model) ||
        !Read(ground+0x84,modifier) || !modifier) return false;
    WeaponParts::Model part{};
    if(WeaponParts::InspectWeapon(executable,weapon,ground,[](uintptr_t at,auto& value){return Read(at,value);},part)){
        unsigned short modifierCount=0;if(!Read(modifier+0x10,modifierCount)||modifierCount!=part.count)return false;
        for(unsigned i=1;i<part.count;++i){WeaponParts::Definition d{};
            if(!Read(part.definitions+i*64,d))return false;
            if(WeaponParts::ClipName(d.name))
                reinterpret_cast<HideNative>(GameAddress::At(executable,0x115DE0))(reinterpret_cast<void*>(ground),i,hidden||!(part.clipMask&(1u<<i)));
        }
    }else {if(index<=0||!ModelBones(model,static_cast<unsigned>(index),bones))return false;
        reinterpret_cast<HideNative>(GameAddress::At(executable,0x115DE0))(reinterpret_cast<void*>(ground),static_cast<unsigned>(index),hidden);}
    return true;
}
bool HeldReference(uintptr_t player,std::uint32_t ref){
    for(const auto slot:{0x328u,0x3A8u}){
        std::uint32_t held=0;unsigned char active=0;
        if(Read(player+slot,held)&&held==ref&&Read(player+slot+4,active)&&active)return true;
    }
    return false;
}
void ClearReleasedMagazines(uintptr_t data,uintptr_t player){
    for(auto& hidden:hiddenMagazines)if(hidden.weapon){
        const bool same=data==currentData&&ResolveRef(hidden.ref)==hidden.weapon;
        if(same&&enabled.load()&&player==currentPlayer&&HeldReference(player,hidden.ref))continue;
        if(same)HideMagazine(hidden.weapon,false);
        hidden={};
    }
}
void RememberHiddenMagazine(const Context& context,bool hidden){
    for(auto& item:hiddenMagazines)if(item.weapon==context.weapon&&item.ref==context.weaponRef){
        if(!hidden)item={};
        return;
    }
    if(hidden)for(auto& item:hiddenMagazines)if(!item.weapon){item={context.weapon,context.weaponRef};return;}
}
bool CreateReserveItem(std::uintptr_t player,std::uint32_t ammoRef,int rounds){
    std::uintptr_t sys=0,engine=0,root=0,owner=0;
    if(rounds<=0||rounds>10000||!ammoRef||
       !Read(GameAddress::At(executable,kSys),sys)||!sys||
       !Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||!Read(engine+0x90,root)||!root||
       !ImageVtable(player,0x100,0xE6FC0))return false;
    const auto ammoTemplate=ResolveRef(ammoRef);
    if(!ImageVtable(ammoTemplate,0x264,0x10E950))return false;
    using Find=void*(__thiscall*)(void*,const char*);
    auto* inventory=reinterpret_cast<Find>(GameAddress::At(executable,0xE6FC0))(reinterpret_cast<void*>(player),"Inventory");
    if(!inventory||!Read(reinterpret_cast<std::uintptr_t>(inventory)+0x24,owner)||owner!=player)return false;

    // SetReserve only updates an existing inventory entry. Use the same
    // native item factory and AddItem path as an ordinary ammo pickup.
    using Factory=void*(__thiscall*)(void*,void*,unsigned,bool,bool);
    auto* ammo=reinterpret_cast<Factory>(GameAddress::At(executable,0x114100))(
        reinterpret_cast<void*>(ammoTemplate),reinterpret_cast<void*>(root),0x4954454d,false,false);
    const auto address=reinterpret_cast<std::uintptr_t>(ammo);
    if(!ImageVtable(address,0x298,0x10EDD0))return false;
    using Ref=std::uint32_t(__thiscall*)(void*);
    const auto ref=reinterpret_cast<Ref>(GameAddress::At(executable,0xE5BC0))(ammo);
    if(!ref||ResolveRef(ref)!=address)return false;
    const auto discardUnowned=[&]{
        std::uint32_t ammoOwner=0;
        if(ResolveRef(ref)==address&&Read(address+0x58,ammoOwner)&&!ammoOwner)
            reinterpret_cast<void(__thiscall*)(void*)>(GameAddress::At(executable,0x10EDD0))(ammo);
    };
    if(!ImageVtable(address,0x2B8,0x307DC0)||
       (!ImageVtable(address,0x25C,0x114000)&&!ImageVtable(address,0x25C,0x114C70))){discardUnowned();return false;}
    std::uintptr_t table=0,state=0;
    if(!Read(address,table)||!Read(table+0x25C,state)){discardUnowned();return false;}
    reinterpret_cast<SetCountNative>(GameAddress::At(executable,0x307DC0))(ammo,rounds);
    using State=bool(__thiscall*)(void*,int,void*);
    if(!reinterpret_cast<State>(state)(ammo,2,nullptr)){discardUnowned();return false;}
    using Add=void*(__thiscall*)(void*,std::uint32_t);
    const auto added=reinterpret_cast<Add>(GameAddress::At(executable,0x1C5400))(inventory,ref);
    if(added!=ammo)discardUnowned();
    return added!=nullptr;
}
bool Apply(const Context& context,const ReloadLogic::AmmoCommand& command) {
    if(!command.resourcesReady)return false;
    if (!enabled.load() || !context.gameplay || !context.supported || context.busy ||
        command.generation!=context.generation || command.weaponId!=context.weaponId || !command.id || command.id<=lastCommand ||
        command.expectedCount!=context.count || command.expectedReserve!=context.reserve || command.expectedChamber!=context.chamber ||
        command.count<0 || command.count>context.capacity+
            (ReloadProfiles::ForType(context.weaponType,context.detachableUpgrade).mechanism==ReloadLogic::Mechanism::Magazine?1:0) || command.reserve<0 || command.reserve>10000 ||
        (command.chamber && command.count==0) || !Writable(context.weapon+0x94,8)) return false;
    // Both count and reserve are aggregate ownership. No implicit fill/reload:
    // ejection, insertion and racking each send one explicit compare-and-set.
    bool paired=false;
    if(command.pairedTransaction){uintptr_t ground=0;WeaponParts::Model parts{};
        paired=(context.weaponType==5||context.weaponType==6)&&Read(context.weapon+0x124,ground)&&ground&&
            WeaponParts::InspectWeapon(executable,context.weapon,ground,[](auto at,auto& value){return Read(at,value);},parts)&&parts.pairedMagazine;
        if(!paired)return false;
    }
    const int worldCapacity=context.capacity*(paired?2:1);
    if(command.parkedBefore<0||command.parkedAfter<0||command.parkedBefore>context.capacity||command.parkedAfter>context.capacity||
       (!paired&&(command.parkedBefore||command.parkedAfter)))return false;
    if (command.worldDelta && (!ReloadProfiles::ForType(context.weaponType,context.detachableUpgrade).supported || command.worldDelta < -(command.stowMagazine?10000:worldCapacity) || command.worldDelta > worldCapacity)) return false;
    if(command.stowMagazine&&(command.worldDelta>0||command.count!=context.count||command.chamber!=context.chamber||
       command.reserve!=context.reserve-command.worldDelta||command.worldMagazine||command.floorMagazine||command.ejectedRounds))return false;
    if(command.testGrantedRounds<0||command.testGrantedRounds>worldCapacity||
       (command.testGrantedRounds&&(!testMagazineSupply.load()||!command.floorMagazine||command.worldMagazine||command.ejectedRounds)))return false;
    if(command.ejectedRounds<0||command.ejectedRounds>1||
       (command.ejectedRounds&&(!context.chamber||command.chamber||command.count!=context.count-1||command.reserve!=context.reserve||command.worldDelta!=1)))return false;
    if(command.floorMagazine&&(!ReloadProfiles::DetachableMagazine(context.weaponType)||command.floorRounds<0||command.floorRounds>worldCapacity||
       command.count!=context.count||command.chamber!=context.chamber||command.worldDelta!=command.floorRounds||command.reserve!=context.reserve+command.testGrantedRounds-command.floorRounds))return false;
    if (command.count+command.reserve+command.worldDelta != context.count+context.reserve+command.testGrantedRounds) return false;
    int freshCount{},freshReserve{}; unsigned char freshChamber{};
    if (!Read(context.weapon+0x94,freshCount) || !Read(context.weapon+0x98,freshChamber) ||
        freshCount!=context.count || (freshChamber!=0)!=context.chamber || ResolveRef(context.weaponRef)!=context.weapon) return false;
    auto reserve=reinterpret_cast<ReserveNative>(GameAddress::At(executable,0x1FD990));
    auto setReserve=reinterpret_cast<SetReserveNative>(GameAddress::At(executable,0x1FDAA0));
    auto setCount=reinterpret_cast<SetCountNative>(GameAddress::At(executable,0x2D1350));
    auto setChamber=reinterpret_cast<SetChamberNative>(GameAddress::At(executable,0x10FAE0));
    void* player=reinterpret_cast<void*>(context.player); void* weapon=reinterpret_cast<void*>(context.weapon);
    freshReserve=reserve(player,weapon); if (freshReserve!=context.reserve) return false;
    setReserve(player,weapon,command.reserve);
    if(command.cosmeticEjection&&!context.reserve&&command.reserve>0&&reserve(player,weapon)==0){
        std::uint32_t ammoRef=0;
        if(Read(context.weapon+0x90,ammoRef))CreateReserveItem(context.player,ammoRef,command.reserve);
    }
    setCount(weapon,command.count); setChamber(weapon,command.chamber);
    int appliedCount{}; unsigned char appliedChamber{};
    const bool ok=Read(context.weapon+0x94,appliedCount) && Read(context.weapon+0x98,appliedChamber) &&
        appliedCount==command.count && (appliedChamber!=0)==command.chamber && reserve(player,weapon)==command.reserve;
    if (!ok) {
        setReserve(player,weapon,context.reserve); setCount(weapon,context.count); setChamber(weapon,context.chamber);
        return false;
    }
    lastCommand=command.id; previousCount=command.count; previousCountValid=true; return true;
}
struct ShieldWeapons {
    struct Item {std::uint32_t ref=0;uintptr_t weapon=0;};
    uintptr_t data=0,player=0,pool=0;
    Item hand[2]{};
} shieldWeapons;
bool SameShieldWeapons(uintptr_t data,uintptr_t player){
    uintptr_t pool=0;
    return Read(GameAddress::At(executable,kRefBuffer),pool)&&pool&&shieldWeapons.pool==pool&&
        shieldWeapons.data==data&&shieldWeapons.player==player;
}
bool ObserveShieldWeapons(uintptr_t data,uintptr_t player){
    if(!SameShieldWeapons(data,player)){
        shieldWeapons={};shieldWeapons.data=data;shieldWeapons.player=player;
        if(!Read(GameAddress::At(executable,kRefBuffer),shieldWeapons.pool)||!shieldWeapons.pool)return false;
    }
    const bool captive=NativeHostageAction::HeldActor(executable,player,[](auto at,auto& value){return Read(at,value);});
    for(unsigned h=0;h<2;++h){
        const auto slot=h?0x3A8u:0x328u;
        std::uint32_t ref=0;unsigned char active=0;
        auto& item=shieldWeapons.hand[h];
        if(!Read(player+slot,ref)||!ref||!Read(player+slot+4,active)||!active){item={};continue;}
        if(!captive&&item.ref!=ref){item={};continue;}
        const auto weapon=ResolveRef(ref);
        if(captive){item={ref,weapon};continue;}
        int count=-1;
        if(item.weapon!=weapon||item.ref!=ref||!Read(weapon+0x94,count)||count!=0)item={};
    }
    return captive;
}
bool ReleasedShieldWeapon(uintptr_t data,uintptr_t player,std::uint32_t ref,uintptr_t weapon){
    if(!SameShieldWeapons(data,player))return false;
    for(const auto& item:shieldWeapons.hand)if(item.weapon==weapon&&item.ref==ref)return true;
    return false;
}
void __fastcall FrameHook(void* pointer,void*) {
    ++frames; originalFrame(pointer);
    if (inFrame || !producer) return;
    uintptr_t data{},player{},table{};
    if (!Read(GameAddress::At(executable,kData),data) || !data || !Read(data+0xA40,player) || !player ||
        reinterpret_cast<uintptr_t>(pointer)!=player || !Read(player,table) || table!=GameAddress::At(executable,0x390E8C)) return;
    const DWORD thread=GetCurrentThreadId();
    unsigned long expected=0; gameThread.compare_exchange_strong(expected,thread);
    if (gameThread.load()!=thread) { ++rejected; return; }
    inFrame=true; ++playerFrames;
    const bool holdingShield=ObserveShieldWeapons(data,player);
    // Item attach/drop and firearm class-call changes must never run inside
    // ModelSpaceBones: the renderer still owns the traversed objects there.
    if(dualRelease.ref&&(!enabled.load()||dualRelease.data!=data||dualRelease.player!=player||
       GetTickCount()-dualRelease.tick>350||ResolveRef(dualRelease.ref)!=dualRelease.weapon))dualRelease={};
    if (const auto callback=handsTick.load()) callback(player);
    Context next{}; next.player=player; next.gameThread=thread;next.holdingShield=holdingShield;
    uintptr_t sys{};
    if (Read(GameAddress::At(executable,kSys),sys) && sys) Read(sys+0x48,next.gameFrame);
    next.availability=enabled.load() ? Gameplay(data,player) : Availability::Disabled;
    next.gameplay=next.availability==Availability::Ready;
    if (next.gameplay){
        Weapon(next);
        if(next.availability==Availability::DualWeapons&&dualRelease.ref){
            Context selected=next;
            selected.dualMagazineEject=true;
            if(Weapon(selected,dualRelease.hand)&&selected.weaponRef==dualRelease.ref&&selected.weapon==dualRelease.weapon){
                if(!selected.busy)next=selected;
            }else dualRelease={};
        }else if(dualRelease.ref)dualRelease={};
    }
    else PausedIdentity(data,player,next);
    ClearReleasedMagazines(data,player);
    if(next.weapon!=currentWeapon||next.weaponRef!=currentRef){
        magazinePresent=true;
        for(const auto& hidden:hiddenMagazines)
            if(hidden.weapon&&hidden.weapon==next.weapon&&hidden.ref==next.weaponRef)magazinePresent=false;
    }
    Invalidate(data,player,next.weapon,next.weaponRef);
    if(next.supported&&lastVerified.supported&&next.weapon==lastVerified.weapon&&next.weaponHand!=lastVerified.weaponHand){++generation;managed=false;lastCommand=0;}
    next.generation=generation;
    if (next.gameplay && next.supported && previousCountValid && next.count<previousCount) {
        next.observedShots=previousCount-next.count; shots+=static_cast<unsigned long>(next.observedShots);
    }
    if (next.supported) { previousCount=next.count; previousCountValid=true; }
    ReloadLogic::AmmoCommand command{};
    const bool previousMagazinePresent=magazinePresent;
    // Invalidate cleared this flag if the player, reference, object or enable
    // epoch changed. Only an existing claim on this identity may survive busy.
    const bool previouslyManaged=managed.load();
    const bool requested=producer(next,command,producerUser);
    // Keep ownership through a pause or another native action so automatic
    // reload/chamber cannot replace an unfinished physical reload. A busy gun
    // cannot be newly claimed; Apply independently rejects every busy commit.
    managed=enabled.load() && next.supported && requested && (!next.busy || previouslyManaged);
    if (command.valid) {
        const bool applied=managed.load() && Apply(next,command);
        if (applied) ++committed; else ++rejected;
        if (!applied) magazinePresent=previousMagazinePresent;
        if (completion) completion(command.id,applied,producerUser);
        if (applied) {
            next.count=command.count; next.reserve=command.reserve; next.chamber=command.chamber;
            // The ammo commit already accounted for this change. The next
            // native tick should count only shots actually fired afterwards.
            previousCount=next.count;
        }
    }
    if(next.dualMagazineEject&&!magazinePresent)dualRelease={};
    if(next.gameplay&&managed.load()&&ReloadProfiles::ForType(next.weaponType,next.detachableUpgrade).mechanism==ReloadLogic::Mechanism::Magazine){
        if(HideMagazine(next.weapon,!magazinePresent)||next.magazineDonorRef||next.weaponGeometry==next.weapon)
            RememberHiddenMagazine(next,!magazinePresent);
    }
    if (next.supported) lastVerified=next;
    else lastVerified={};
    // A credit changes the reserve shared by all matching weapons. Wait for
    // a frame without a load/debit so the FSM observes the last ACK first.
    if(!command.valid&&recycleCartridges)recycleCartridges(player);
    inFrame=false;
}
bool Owned(void* player,void* weapon) {
    if (!enabled.load() || !managed.load() || GetCurrentThreadId()!=gameThread.load() ||
        reinterpret_cast<uintptr_t>(player)!=currentPlayer || reinterpret_cast<uintptr_t>(weapon)!=currentWeapon) return false;
    uintptr_t data{},freshPlayer{}; std::uint32_t heldRef{}; unsigned char active{};
    return Read(GameAddress::At(executable,kData),data) && data==currentData && Read(data+0xA40,freshPlayer) && freshPlayer==currentPlayer &&
        Read(freshPlayer+(lastVerified.weaponHand?0x3A8:0x328),heldRef) && heldRef==currentRef && Read(freshPlayer+(lastVerified.weaponHand?0x3AC:0x32C),active) && active &&
        !OppositeFirearm(freshPlayer,lastVerified.weaponHand) && ResolveRef(currentRef)==currentWeapon && Unscripted(freshPlayer);
}
bool EmptyReceiver(void* player,void* weapon){
    const auto item=reinterpret_cast<uintptr_t>(weapon);
    if(!item||!enabled.load()||GetCurrentThreadId()!=gameThread.load()||
       reinterpret_cast<uintptr_t>(player)!=currentPlayer)return false;
    for(const auto& hidden:hiddenMagazines)if(hidden.weapon==item){
        uintptr_t data=0,hero=0;
        std::uint32_t left=0,right=0;unsigned char leftActive=0,rightActive=0;
        return Read(GameAddress::At(executable,kData),data)&&data&&data==currentData&&
            Read(data+0xA40,hero)&&hero==currentPlayer&&ResolveRef(hidden.ref)==item&&Unscripted(hero)&&
            Read(hero+0x328,left)&&Read(hero+0x3A8,right)&&left&&right&&left!=right&&
            Read(hero+0x32C,leftActive)&&leftActive&&Read(hero+0x3AC,rightActive)&&rightActive&&
            (hidden.ref==left||hidden.ref==right);
    }
    return false;
}
bool CaptiveReload(void* player,void* weapon){
    const auto hero=reinterpret_cast<uintptr_t>(player),item=reinterpret_cast<uintptr_t>(weapon);
    if(GetCurrentThreadId()!=gameThread.load()||hero!=currentPlayer||!item||
       !NativeHostageAction::Owns(executable,hero,[](auto at,auto& value){return Read(at,value);}))return false;
    for(const auto slot:{0x328u,0x3A8u}){std::uint32_t ref=0;unsigned char active=0;
        if(Read(hero+slot,ref)&&ref&&Read(hero+slot+4,active)&&active&&ResolveRef(ref)==item){
            ObserveShieldWeapons(currentData,hero);
            return true;
        }}
    return false;
}
bool AutomaticEmptyReload(void* player,void* weapon,uintptr_t caller) {
    // Both native producers call the same Reload virtual: the player update
    // and the weapon-control update used while firing. Suppressing only the
    // former still reloads immediately when the trigger empties a magazine.
    // The explicit Reload command returns to 0x234EAC and must pass through,
    // including at zero rounds. Keep scripts/message dispatch native as well.
    const bool physical=enabled.load();
    if((caller!=GameAddress::At(executable,0x23E7F5)&&caller!=GameAddress::At(executable,0x2307E9))||
       GetCurrentThreadId()!=gameThread.load()||reinterpret_cast<uintptr_t>(player)!=currentPlayer||!weapon)return false;
    int count=-1;std::uint32_t held=0;unsigned char active=0;
    uintptr_t data=0,hero=0;
    if(!Read(GameAddress::At(executable,kData),data)||data!=currentData||
       !Read(data+0xA40,hero)||hero!=currentPlayer)return false;
    for(const auto slot:{0x328u,0x3A8u})
        if(Read(hero+slot,held)&&held&&Read(hero+slot+4,active)&&active&&
           ResolveRef(held)==reinterpret_cast<uintptr_t>(weapon)&&
           Read(reinterpret_cast<uintptr_t>(weapon)+0x94,count)&&count==0)
            return ReleasedShieldWeapon(data,hero,held,reinterpret_cast<uintptr_t>(weapon))||
                (Unscripted(hero)&&(!autoReload.load()||physical)&&(!physical||Gameplay(data,hero)==Availability::Ready));
    return false;
}
bool PhysicalPickupReload(void* player,void* weapon){
    const auto hero=reinterpret_cast<uintptr_t>(player),item=reinterpret_cast<uintptr_t>(weapon);
    if(!knownMagazine||!enabled.load()||GetCurrentThreadId()!=gameThread.load()||hero!=currentPlayer||!item)return false;
    uintptr_t data=0,currentHero=0;
    if(!Read(GameAddress::At(executable,kData),data)||data!=currentData||
       !Read(data+0xA40,currentHero)||currentHero!=hero||Gameplay(data,hero)!=Availability::Ready)return false;
    for(const auto slot:{0x328u,0x3A8u}){
        std::uint32_t ref=0;unsigned char active=0,other=0;
        if(Read(hero+slot,ref)&&ref&&Read(hero+slot+4,active)&&active&&
           Read(hero+(slot==0x328u?0x3ACu:0x32Cu),other)&&!other&&ResolveRef(ref)==item)
            return knownMagazine(hero,item,ref);
    }
    return false;
}
bool ConsumeManualReload(void* player,void* weapon) {
    AcquireSRWLockExclusive(&manualReloadLock);
    const auto request=manualReload;
    if(!request.player){ReleaseSRWLockExclusive(&manualReloadLock);return false;}
    uintptr_t pool=0,data=0,hero=0;
    if(GetTickCount()-request.tick>1000||!Read(GameAddress::At(executable,kRefBuffer),pool)||pool!=request.refPool||
       !Read(GameAddress::At(executable,kData),data)||data!=request.data||
       !Read(data+0xA40,hero)||hero!=request.player){
        manualReload={};ReleaseSRWLockExclusive(&manualReloadLock);return false;
    }
    bool accepted=false;
    if(reinterpret_cast<uintptr_t>(player)==request.player&&request.player==currentPlayer&&
       GetCurrentThreadId()==gameThread.load()){
        bool stillHeld=false;
        for(const auto slot:{0x328u,0x3A8u}){
            std::uint32_t ref=0;unsigned char active=0;
            if(Read(request.player+slot,ref)&&ref==request.ref){
                stillHeld=true;
                if(Read(request.player+slot+4,active)&&active&&ResolveRef(ref)==reinterpret_cast<uintptr_t>(weapon)){
                    unsigned char reloading=1,chambering=1;uintptr_t manager=0,action=0;int id=0;
                    // Do not spend the one request on an update while a native
                    // action still owns the weapon. R's eventual safe attempt
                    // may arrive after the input helper's short key pulse.
                    if(Read(reinterpret_cast<uintptr_t>(weapon)+0xA1,reloading)&&!reloading&&
                       Read(reinterpret_cast<uintptr_t>(weapon)+0xA2,chambering)&&!chambering&&
                       Read(request.player+0x17C,manager)&&
                       (!manager||(Read(manager+4,action)&&(!action||(Read(action+4,id)&&!id))))){
                        accepted=true;manualReload={};break;
                    }
                }
            }
        }
        if(!stillHeld)manualReload={};
    }
    ReleaseSRWLockExclusive(&manualReloadLock);return accepted;
}
void __fastcall ReloadHook(void* player,void*,void* weapon) {
    if (Owned(player,weapon)||EmptyReceiver(player,weapon)||CaptiveReload(player,weapon)||PhysicalPickupReload(player,weapon)) {
        ++blockedReload; return;
    }
    // A's native R pulse can reach the same weapon-control call site as an
    // automatic reload. Only an explicit, single-use notice from the final
    // filtered gesture may override that guard, never a held raw A button.
    if(!ConsumeManualReload(player,weapon)&&
       AutomaticEmptyReload(player,weapon,reinterpret_cast<uintptr_t>(__builtin_return_address(0)))){
        ++blockedReload;return;
    }
    originalReload(player,weapon);
}
void __fastcall ChamberHook(void* player,void*,void* weapon) {
    if (Owned(player,weapon)||EmptyReceiver(player,weapon)) { ++blockedChamber; return; }
    originalChamber(player,weapon);
}
} // namespace

bool RegisterHandsTick(std::uint32_t version, PlayerTick::Callback callback) {
    if (!installed.load() || version!=PlayerTick::Version || !callback) return false;
    PlayerTick::Callback expected=nullptr;
    return handsTick.compare_exchange_strong(expected,callback) || expected==callback;
}

const char* AvailabilityName(Availability availability) {
    switch (availability) {
        case Availability::NoPlayer:return "no_player";
        case Availability::Disabled:return "disabled";
        case Availability::NotFocused:return "not_focused";
        case Availability::GamePaused:return "game_paused";
        case Availability::Menu:return "menu";
        case Availability::Cutscene:return "cutscene";
        case Availability::Ragdoll:return "ragdoll";
        case Availability::InvalidRuntime:return "invalid_runtime";
        case Availability::NoRightWeapon:return "no_weapon";
        case Availability::DualWeapons:return "dual_weapons";
        case Availability::InvalidWeapon:return "invalid_weapon";
        case Availability::UnsupportedWeapon:return "unsupported_weapon";
        case Availability::UnsupportedAmmo:return "unsupported_ammo";
        case Availability::InvalidAmmo:return "invalid_ammo";
        case Availability::Busy:return "busy";
        case Availability::Ready:return "ready";
    }
    return "invalid_runtime";
}

bool Install(uintptr_t exeBase,FrameFn frame,CommitFn commit,void* user,KnownMagazineFn guard,RecycleFn recycle) {
    if (installed.load()) return exeBase==executable && frame==producer && commit==completion && user==producerUser && guard==knownMagazine&&recycle==recycleCartridges;
    if (!exeBase || !frame || GameAddress::At(exeBase,0x59BF2C)<exeBase) return false;
#if !defined(RELOAD_GAME_TEST)
    wchar_t path[32768]{}; char digest[65]{};
    if (!GetModuleFileNameW(nullptr,path,32768) || !HashFile(path,digest) || !GameProfile::SupportedHash(digest)) return false;
#endif
    executable=exeBase;
    const bool signatures=Signature(kFrame,frameSig) && Signature(kReload,reloadSig) && Signature(kChamber,chamberSig) &&
        Signature(0xE5BE0,refSig) && Signature(0x2D1350,setCountSig) && Signature(0x10FAE0,setChamberSig) &&
        Signature(0x10FA20,capacitySig) && Signature(0x1FD990,reserveSig) && Signature(0x1FDAA0,setReserveSig) &&
        Signature(0x111210,itemRootSig) && Signature(0xE5E40,geomMatSig) && Signature(0xE6990,geomRootSig) &&
        Signature(0x6F0F0,boneSig) && Signature(0x24D8D0,typeSig) && Signature(0x115DE0,hideSig);
    if (!signatures) { executable=0; return false; }
    void* targets[]{reinterpret_cast<void*>(GameAddress::At(exeBase,kFrame)),reinterpret_cast<void*>(GameAddress::At(exeBase,kReload)),reinterpret_cast<void*>(GameAddress::At(exeBase,kChamber))};
    void* detours[]{reinterpret_cast<void*>(&FrameHook),reinterpret_cast<void*>(&ReloadHook),reinterpret_cast<void*>(&ChamberHook)};
    void** originals[]{reinterpret_cast<void**>(&originalFrame),reinterpret_cast<void**>(&originalReload),reinterpret_cast<void**>(&originalChamber)};
    int created=0,active=0;
    auto rollback=[&]() {
        for (int i=active-1;i>=0;--i) MH_DisableHook(targets[i]);
        for (int i=created-1;i>=0;--i) MH_RemoveHook(targets[i]);
        executable=0; producer=nullptr; completion=nullptr; producerUser=nullptr;knownMagazine=nullptr;recycleCartridges=nullptr;
    };
    for (;created<3;++created) if (MH_CreateHook(targets[created],detours[created],originals[created])!=MH_OK) { rollback(); return false; }
    producer=frame; completion=commit; producerUser=user;knownMagazine=guard;recycleCartridges=recycle;
    for (;active<3;++active) if (MH_EnableHook(targets[active])!=MH_OK) { rollback(); return false; }
    installed=true; return true;
}
bool ReturnCartridges(std::uintptr_t player,std::uint32_t ammoTemplate,int rounds){
    std::uintptr_t data=0,hero=0;
    return inFrame&&GetCurrentThreadId()==gameThread.load()&&player&&player==currentPlayer&&rounds>=1&&rounds<=2&&
        Read(GameAddress::At(executable,kData),data)&&data&&data==currentData&&Read(data+0xA40,hero)&&hero==player&&
        Gameplay(data,player)==Availability::Ready&&CreateReserveItem(player,ammoTemplate,rounds);
}
void SetEnabled(bool value) {
    if (enabled.exchange(value)!=value) ++enableEpoch;
    if (!value) managed=false;
}
void SetTestMagazineSupply(bool value){testMagazineSupply=value;}
void SetAutoReload(bool value){autoReload=value;}
bool AuthorizeManualReload(std::uint32_t version,uintptr_t player,std::uint32_t ref){
    uintptr_t pool=0,data=0,hero=0;bool held=false;
    if(version!=1||!installed.load()||!player||!ref||
       !Read(GameAddress::At(executable,kRefBuffer),pool)||!pool||
       !Read(GameAddress::At(executable,kData),data)||!data||!Read(data+0xA40,hero)||hero!=player)return false;
    for(const auto slot:{0x328u,0x3A8u}){
        std::uint32_t current=0;unsigned char active=0;
        if(Read(player+slot,current)&&current==ref&&Read(player+slot+4,active)&&active)held=true;
    }
    if(!held)return false;
    AcquireSRWLockExclusive(&manualReloadLock);
    manualReload={player,data,pool,ref,GetTickCount()};
    ReleaseSRWLockExclusive(&manualReloadLock);return true;
}
void SetButtonReload(bool,InteractionBridge::ReadState) {
    // Compatibility entry: normal button reload must never own native Reload.
}
bool RequestNativeReload(const Context& c){
    if(!inFrame||GetCurrentThreadId()!=gameThread.load()||!originalReload||
       !c.gameplay||!c.supported||c.busy||!c.reserve||
       c.player!=currentPlayer||c.weapon!=currentWeapon||c.weaponRef!=currentRef||
       c.count>=c.capacity||ReloadProfiles::MagazinePistol(c.weaponType))return false;
    managed=false;
    originalReload(reinterpret_cast<void*>(c.player),reinterpret_cast<void*>(c.weapon));
    return true;
}
bool RequestDualReload(std::uintptr_t player,std::uint32_t ref,unsigned hand){
    if(!inFrame||GetCurrentThreadId()!=gameThread.load()||!originalReload||!player||!ref||hand>1)return false;
    std::uintptr_t data=0,hero=0;
    if(!Read(GameAddress::At(executable,kData),data)||!data||!Read(data+0xA40,hero)||hero!=player||
       Gameplay(data,player)!=Availability::Ready||!Unscripted(player))return false;
    Context current{};
    current.player=player;
    if(!Weapon(current,int(hand))||current.weaponRef!=ref||current.busy)return false;
    if(enabled.load()){
        if(dualRelease.ref||!ReloadProfiles::DetachableMagazine(current.weaponType)||
           ReloadProfiles::ForType(current.weaponType,current.detachableUpgrade).mechanism!=ReloadLogic::Mechanism::Magazine)return false;
        dualRelease={data,player,current.weapon,ref,int(hand),GetTickCount()};
        return true;
    }
    if(!current.reserve||current.count>=current.capacity)return false;
    // Glacier already has distinct reload actions for left and right weapon
    // instances. Calling the action directly avoids the keyboard R binding,
    // which selects the right-hand weapon regardless of the controller.
    originalReload(reinterpret_cast<void*>(player),reinterpret_cast<void*>(current.weapon));
    return true;
}
bool SetMagazinePresent(bool present) {
    if (!inFrame || GetCurrentThreadId()!=gameThread.load() || !currentWeapon) return false;
    magazinePresent=present; return true;
}
Stats Snapshot() {
    return {installed.load(),managed.load(),frames.load(),playerFrames.load(),rejected.load(),committed.load(),
        blockedReload.load(),blockedChamber.load(),shots.load(),lastPlayer.load(),lastWeapon.load(),reportedGeneration.load(),gameThread.load()};
}
} // namespace ReloadGame
