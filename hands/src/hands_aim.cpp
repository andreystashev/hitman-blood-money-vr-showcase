#define WIN32_LEAN_AND_MEAN
#include "../../src/native_hostage_action.hpp"
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include "MinHook.h"
#include "hands_aim.hpp"
#include "../../interaction/src/item_policy.hpp"
#include "hands_scope_ui.hpp"
#include "hands_weapon_grip.hpp"
#include "weapon_grip_variant.hpp"
#include "hands_native_laser.hpp"
#include "../../reload/src/weapon_parts.hpp"
#include "../../src/profile.hpp"

static_assert(sizeof(void*) == 4, "Blood Money aim backend requires x86");
namespace HandsAim {
namespace {
constexpr uintptr_t kSetTarget = 0x10FB10, kFireRound = 0x1142F0;
constexpr uintptr_t kFireStart=0x1125B0;
constexpr uintptr_t kWeaponState=0x114C70;
constexpr uintptr_t kSegment = 0x25AFE0, kScope = 0x1F1810;
constexpr uintptr_t kGetLeftWeapon = 0x11DC30, kGetRightWeapon = 0x11DBF0;
constexpr float kAimRange = 10000;
constexpr DWORD kMaximumAge = 100;
using SetTargetFn = void (__thiscall*)(void*, const float*);
using FireRoundFn = void (__thiscall*)(void*);
using WeaponStateFn = bool (__thiscall*)(void*,unsigned,void*);
using SegmentFn = void (__thiscall*)(void*);
using ScopeFn = bool (__thiscall*)(void*);
using GetWeaponFn = void* (__thiscall*)(void*);
using RootMuzzleFn = void (__thiscall*)(void*, float*);
using TransformFn = void (__thiscall*)(void*, float*, float*);
using GetGeometryFn = void* (__thiscall*)(void*);
SetTargetFn originalTarget = nullptr;
FireRoundFn originalFire = nullptr;
FireRoundFn originalFireStart = nullptr;
SegmentFn originalSegment = nullptr;
ScopeFn originalScope = nullptr;
uintptr_t executable = 0;
std::atomic<bool> installed{false};
std::atomic<unsigned long> targets{0}, rays{0}, shots{0}, rejected{0};
std::atomic<unsigned long> handShots[2]{};
std::atomic<unsigned long> triggerStarts[2]{},triggerEnds[2]{};
std::atomic<unsigned long> scopeAimRefreshes[2]{};
std::atomic<int> triggerType[2]{{-1},{-1}},triggerCount[2]{{-1},{-1}},triggerState[2]{{-1},{-1}};
std::atomic<int> triggerChamber[2]{{-1},{-1}},triggerReason[2]{};
uintptr_t triggerPlayer=0,triggerWeapons[2]{};
bool triggerHeld[2]{};
DWORD triggerThread=0;
SRWLOCK frameLock = SRWLOCK_INIT;
struct Frame {
    uintptr_t player = 0;
    uintptr_t weapons[2]{};
    Ray hands[2]{};
    DWORD tick = 0;
    DWORD handTick[2]{};
    unsigned scopeDerivedMask=0;
    uintptr_t scopeCamera[2]{};
    bool enabled = false;
    unsigned fireMask=3;
    unsigned firearmMask=3,laserUpgradeMask=0,shotgunMask=0;
    std::uint64_t press[2]{};
} frame;
std::uint64_t pressSequence[2]{};
struct SniperPress {uintptr_t player=0,weapon=0;std::uint64_t serial=0;} sniperPress[2];
bool W2000(uintptr_t weapon){
    using TypeFn=int(__cdecl*)(void*);
    return reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(weapon))==4;
}
void Presses(Frame& next){
    for(unsigned h=0;h<2;++h){if((next.fireMask&(1u<<h))&&!(frame.fireMask&(1u<<h)))++pressSequence[h];next.press[h]=pressSequence[h];}
}
thread_local uintptr_t firingPlayer = 0;
thread_local bool inTarget = false;
using CasingGuardFn=BOOL(__cdecl*)(std::uint32_t,std::uint32_t);
#if defined(HANDS_AIM_TEST)
CasingGuardFn casingGuardForTests=nullptr;
#endif
bool ManagedCasing(uintptr_t player,uintptr_t weapon){
#if defined(HANDS_AIM_TEST)
    if(casingGuardForTests)return casingGuardForTests(static_cast<std::uint32_t>(player),static_cast<std::uint32_t>(weapon))!=FALSE;
#endif
    const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll");
    const auto guard=reload?reinterpret_cast<CasingGuardFn>(GetProcAddress(reload,"BloodMoneyReload_SuppressShotCasing")):nullptr;
    return guard&&guard(static_cast<std::uint32_t>(player),static_cast<std::uint32_t>(weapon))!=FALSE;
}
SRWLOCK reticleLock=SRWLOCK_INIT;
CameraAim::Targets reticles{};
struct LaserSurface {
    uintptr_t player=0,weapon=0;
    DWORD tick=0;
    float point[3]{};
    bool queried=false,hit=false;
} leftSurface;
std::atomic<int> barrelAxis[2]{{-1},{-1}};
std::atomic<unsigned long> gripResolved[2]{},gripRejected[2]{};

using GeometryTransformFn=void (__thiscall*)(void*,float*,float*);
struct AttachedGeometry { unsigned reference,bone;float basis[9],position[3]; };
static_assert(sizeof(AttachedGeometry)==0x38,"Verified native attachment size");

bool Read(uintptr_t address, void* output, SIZE_T count) {
    if (!address || address+count < address || !output) return false;
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             output, count, &copied) && copied == count;
}
template<class T> bool Read(uintptr_t address, T& output) {
    return Read(address, &output, sizeof(output));
}
bool Writable(uintptr_t address, SIZE_T bytes) {
    MEMORY_BASIC_INFORMATION page{};
    if (!address || address+bytes < address ||
        !VirtualQuery(reinterpret_cast<void*>(address), &page, sizeof(page)) ||
        page.State != MEM_COMMIT || page.Protect & (PAGE_GUARD|PAGE_NOACCESS)) return false;
    const DWORD protection = page.Protect & 0xff;
    return (protection == PAGE_READWRITE || protection == PAGE_WRITECOPY ||
            protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY) &&
        address+bytes <= reinterpret_cast<uintptr_t>(page.BaseAddress)+page.RegionSize;
}
bool Finite(const float* value, unsigned count) {
    for (unsigned i = 0; i < count; ++i)
        if (!std::isfinite(value[i]) || std::fabs(value[i]) > 1e8f) return false;
    return true;
}
bool ValidRay(const Ray& ray) {
    if (!ray.active || !Finite(ray.origin,3) || !Finite(ray.direction,3)) return false;
    const float d = ray.direction[0]*ray.direction[0]+ray.direction[1]*ray.direction[1]+
                    ray.direction[2]*ray.direction[2];
    return std::fabs(d-1) < .002f;
}
Frame Current() {
    AcquireSRWLockShared(&frameLock);
    const Frame result = frame;
    ReleaseSRWLockShared(&frameLock);
    return result;
}
bool Player(uintptr_t& data, uintptr_t& player) {
    return executable && Read(GameAddress::At(executable,0x42083C),data) && data &&
        Read(data+0xA40,player) && player;
}
bool Gameplay(uintptr_t data, uintptr_t player) {
#if !defined(HANDS_AIM_TEST)
    DWORD foreground = 0;
    GetWindowThreadProcessId(GetForegroundWindow(),&foreground);
    if (foreground != GetCurrentProcessId()) return false;
#endif
    uintptr_t menu = 0, gui = 0, sys = 0, engine = 0, modifier = 0, ragdoll = 0;
    DWORD windows = 0;
    unsigned char paused = 0, cutscene = 0, ragdollActive = 0;
    if (!Read(GameAddress::At(executable,0x420820),sys) || !sys || !Read(sys+GameLayout::SystemEngineOffset(),engine) || !engine ||
        !Read(engine+0xBC,paused) || paused || !Read(data+0xA1C,menu) || !menu ||
        !Read(menu+4,gui) || !gui || !Read(gui+0x31C,windows) ||
        (windows && !HandsScopeUI::OpticalOverlay(player,gui,windows)) ||
        !Read(player+0x88,cutscene) || cutscene || !Read(player+0x84,modifier) ||
        !modifier || !Read(modifier+0x308,ragdoll)) return false;
    return !ragdoll || (Read(ragdoll+0x21B,ragdollActive) && !ragdollActive);
}
uintptr_t Weapon(uintptr_t player,unsigned hand);
bool Fresh(const Frame& source, unsigned hand) {
    uintptr_t data = 0, player = 0;
    const bool fresh=installed.load() && source.enabled && hand < 2 && ValidRay(source.hands[hand]) &&
        GetTickCount()-source.handTick[hand] <= kMaximumAge && Player(data,player) &&
        player == source.player && Gameplay(data,player);
    if(!fresh||!(source.scopeDerivedMask&(1u<<hand)))return fresh;
    uintptr_t camera=0;int mode=0;
    return Read(player+0xB50,camera)&&camera&&camera==source.scopeCamera[hand]&&
        Read(camera+0xD0,mode)&&mode==3&&Weapon(player,hand)==source.weapons[hand];
}
bool Virtual(uintptr_t object, unsigned slot, uintptr_t& method) {
    uintptr_t table = 0;
    if (!Read(object,table) || !table || !Read(table+4*slot,method)) return false;
#if defined(HANDS_AIM_TEST)
    MEMORY_BASIC_INFORMATION page{};
    return VirtualQuery(reinterpret_cast<void*>(method),&page,sizeof(page)) &&
        page.State == MEM_COMMIT && !(page.Protect & (PAGE_GUARD|PAGE_NOACCESS));
#else
    return method >= GameAddress::At(executable,0x1000) && method < GameAddress::At(executable,0x352000);
#endif
}
uintptr_t Weapon(uintptr_t player, unsigned hand) {
    uintptr_t method = 0;
    if (hand > 1 || !Virtual(player,hand ? 307 : 306,method)) return 0;
#if !defined(HANDS_AIM_TEST)
    if (method != GameAddress::At(executable,(hand ? kGetRightWeapon : kGetLeftWeapon))) return 0;
#endif
    return reinterpret_cast<uintptr_t>(reinterpret_cast<GetWeaponFn>(method)(
        reinterpret_cast<void*>(player)));
}
int OwnedHand(uintptr_t player, uintptr_t weapon) {
    if (!weapon) return -1;
    if (Weapon(player,1) == weapon) return 1;
    if (Weapon(player,0) == weapon) return 0;
    return -1;
}
bool Muzzle(uintptr_t weapon, float output[3]) {
    uintptr_t getMuzzle = 0, rootMuzzle = 0;
    // The original RootMuzzle method asserts if projectile-align is absent.
    // Check that getter first; do not turn melee items into firearms.
    if (!Virtual(weapon,183,getMuzzle) || !Virtual(weapon,184,rootMuzzle) ||
        !reinterpret_cast<GetGeometryFn>(getMuzzle)(reinterpret_cast<void*>(weapon))) return false;
    reinterpret_cast<RootMuzzleFn>(rootMuzzle)(reinterpret_cast<void*>(weapon),output);
    return Finite(output,3);
}
bool LaserUpgrade(uintptr_t weapon) {
    uintptr_t getter=0,laser=0;
    if(!Virtual(weapon,0x274/4,getter))return false;
#if !defined(HANDS_AIM_TEST)
    if(getter!=GameAddress::At(executable,0x10F060))return false;
#endif
    const auto templ=reinterpret_cast<uintptr_t>(reinterpret_cast<GetGeometryFn>(getter)(reinterpret_cast<void*>(weapon)));
    if(!templ||!Virtual(templ,0x310/4,laser))return false;
#if !defined(HANDS_AIM_TEST)
    if(laser!=GameAddress::At(executable,0x24EAC0))return false;
#endif
    using HasLaserFn=bool(__thiscall*)(void*);
    return reinterpret_cast<HasLaserFn>(laser)(reinterpret_cast<void*>(templ));
}
bool Point(const Frame& source, unsigned hand, uintptr_t weapon, float point[3],
           float* origin = nullptr) {
    if (!Fresh(source,hand)) return false;
    float muzzle[3]{};
    if (!Muzzle(weapon,muzzle)) return false;
    for (unsigned axis = 0; axis < 3; ++axis)
        point[axis] = muzzle[axis]+source.hands[hand].direction[axis]*kAimRange;
    if (origin) std::memcpy(origin,muzzle,sizeof(muzzle));
    return Finite(point,3);
}
struct AimExclusion {
    uintptr_t geometry[3]{};unsigned removed[3]{};unsigned count=0;
    using FlagsFn=void(__thiscall*)(void*,unsigned,unsigned);
    AimExclusion(uintptr_t player,uintptr_t left,uintptr_t right,bool allowed=true){
        if(!allowed)return;
        const uintptr_t objects[]{player,left,right};
        for(const auto object:objects){
            uintptr_t geom=0;unsigned flags=0;
            if(!object||!Read(object+4,geom)||!geom||!Read(geom+0x3C,flags))continue;
            bool duplicate=false;for(unsigned i=0;i<count;++i)duplicate=duplicate||geometry[i]==geom;
            if(duplicate||!(flags&2u))continue;
            geometry[count]=geom;removed[count++]=flags&2u;
            reinterpret_cast<FlagsFn>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),0,flags&2u);
        }
    }
    ~AimExclusion(){
        while(count){--count;reinterpret_cast<FlagsFn>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geometry[count]),removed[count],0);}
    }
};

bool NativeLaserFrame(HandsNativeLaser::Frame& out){
    out={};
    const Frame source=Current();uintptr_t data=0,player=0;
    if(!source.enabled||!Player(data,player)||player!=source.player)return false;
    out.configured=true;out.player=player;
    if(originalScope&&originalScope(reinterpret_cast<void*>(player)))return true;
    for(unsigned h=0;h<2;++h){
        out.weapons[h]=Weapon(player,h);
        if((source.firearmMask&(1u<<h))&&out.weapons[h]&&out.weapons[h]==source.weapons[h]&&
           Fresh(source,h)&&LaserUpgrade(out.weapons[h])&&
           Point(source,h,out.weapons[h],out.end[h],out.start[h]))out.mask|=1u<<h;
    }
    if(out.weapons[0]==out.weapons[1]&&out.mask==3u)out.mask&=~1u;
    return true;
}

void __fastcall SetTarget(void* item, void*, const float* point) {
    if (inTarget) { originalTarget(item,point); return; }
    inTarget = true;
    const Frame source = Current();
    uintptr_t data = 0, player = 0;
    float controllerPoint[3]{};
    const int hand = source.enabled && Player(data,player)
        ? OwnedHand(player,reinterpret_cast<uintptr_t>(item)) : -1;
    if (hand >= 0 && Point(source,static_cast<unsigned>(hand),
                           reinterpret_cast<uintptr_t>(item),controllerPoint)) {
        originalTarget(item,controllerPoint); ++targets;
    } else originalTarget(item,point);
    inTarget = false;
}

void __fastcall FireRound(void* item, void*) {
    const Frame source = Current();
    uintptr_t data = 0, player = 0;
    const int hand = source.enabled && Player(data,player)
        ? OwnedHand(player,reinterpret_cast<uintptr_t>(item)) : -1;
    if (hand < 0) { originalFire(item); return; }
    if(!(source.fireMask&(1u<<hand))) { ++rejected;return; }
    float controllerPoint[3]{}, previous[3]{};
    const uintptr_t itemAddress = reinterpret_cast<uintptr_t>(item);
    // VR stays configured during a temporary tracking/focus loss. Block only
    // that player's affected hand; never let it fire at the old mouse target.
    if (!Point(source,static_cast<unsigned>(hand),itemAddress,controllerPoint) ||
        !Read(itemAddress+0x84,previous) || !Writable(itemAddress+0x84,sizeof(previous))) {
        ++rejected; return;
    }
    struct Restore {
        void* item;
        float previous[3];
        uintptr_t oldFiringPlayer;
        ~Restore() {
            originalTarget(item,previous);
            firingPlayer = oldFiringPlayer;
        }
    } restore{item,{previous[0],previous[1],previous[2]},firingPlayer};
    // The outer weapon updater owns ammunition, including custom wrappers
    // (64E3C0 -> base FireRound -> return -> updater debit). Never debit here.
    originalTarget(item,controllerPoint);
    firingPlayer = player;
    struct CasingLease {
        uintptr_t item;unsigned original=0;bool changed=false;
        CasingLease(uintptr_t who,uintptr_t object):item(object){
            if(Read(item+0xBC,original)&&(!original||Writable(item+0xBC,4))&&ManagedCasing(who,item)&&original){
                const unsigned zero=0;std::memcpy(reinterpret_cast<void*>(item+0xBC),&zero,4);changed=true;
            }
        }
        ~CasingLease(){unsigned current=0;
            if(changed&&Read(item+0xBC,current)&&!current&&Writable(item+0xBC,4))
                std::memcpy(reinterpret_cast<void*>(item+0xBC),&original,4);
        }
    } casing(player,itemAddress);
    originalFire(item);
    ++shots; ++handShots[hand];
}

void __fastcall FireStart(void* item,void*) {
    const Frame source=Current();
    uintptr_t data=0,player=0;
    const int hand=source.enabled&&Player(data,player)?
        OwnedHand(player,reinterpret_cast<uintptr_t>(item)):-1;
    if(hand<0) {originalFireStart(item);return;}
    // Stop the unselected weapon before its burst/class-call starts. Blocking
    // only projectile creation could still spend ammunition in native events.
    if(!(source.fireMask&(1u<<hand))||!Fresh(source,static_cast<unsigned>(hand))) {
        ++rejected;return;
    }
    const auto weapon=reinterpret_cast<uintptr_t>(item);
    if(W2000(weapon)){
        auto& used=sniperPress[hand];
        if(used.player==player&&used.weapon==weapon&&used.serial==source.press[hand]){++rejected;return;}
        unsigned operation=0;
        if(!Read(weapon+0xA8,operation)||!Writable(weapon+0xA8,sizeof(operation))){++rejected;return;}
        // Use native one-round burst calculation. Only the physical W2000
        // trigger is semi-auto; never debit/refund ammo in the VR adapter.
        const unsigned single=1;std::memcpy(reinterpret_cast<void*>(weapon+0xA8),&single,sizeof(single));
        used={player,weapon,source.press[hand]};
        originalFireStart(item);
        std::memcpy(reinterpret_cast<void*>(weapon+0xA8),&operation,sizeof(operation));
        return;
    }
    originalFireStart(item);
}

__attribute__((noinline)) bool __fastcall InScope(void* owner, void*) {
    // Native FireRound moves scoped bullets to the camera. For a controller
    // shot retain the physical muzzle; scope mode elsewhere remains untouched.
    const uintptr_t caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
    if (firingPlayer && reinterpret_cast<uintptr_t>(owner) == firingPlayer &&
        caller == GameAddress::At(executable,0x114589)) return false;
    return originalScope(owner);
}

void __fastcall CalculateSegment(void* segment, void*) {
    const Frame source = Current();
    uintptr_t data = 0, player = 0, playerSegment = 0;
    const uintptr_t address = reinterpret_cast<uintptr_t>(segment);
    CameraAim::Targets next{};next.bytes=sizeof(next);next.version=CameraAim::Version;next.tick=GetTickCount();
    if (source.enabled && Player(data,player) && source.player == player &&
        Read(player+0x814,playerSegment) && playerSegment == address && Writable(address,0x4C)) {
        const uintptr_t weapons[2]={Weapon(player,0),Weapon(player,1)};
        float end[2][3]{},start[2][3]{};bool valid[2]{};
        for(unsigned hand=0;hand<2;++hand)
            valid[hand]=weapons[hand]&&Point(source,hand,weapons[hand],end[hand],start[hand]);
        if(weapons[0]==weapons[1])valid[0]=false;
        // The stock wrapper excludes the player and its primary weapon only.
        // A separate left ray must exclude both independently held items.
        AimExclusion exclusion(player,weapons[0],weapons[1],valid[0]||valid[1]);
        auto calculate=[&](unsigned hand) {
            // Native +C is also a ray-start offset: misses * min(+4,4000)
            // * .25. Starting at 3 skipped up to 30m of nearby geometry.
            // A new controller ray has no miss history; clear its hit separately.
            const DWORD misses = 0, noObject = 0;
            std::memcpy(reinterpret_cast<void*>(address+0xC),&misses,4);
            std::memcpy(reinterpret_cast<void*>(address+0x10),start[hand],sizeof(start[hand]));
            std::memcpy(reinterpret_cast<void*>(address+0x1C),end[hand],sizeof(end[hand]));
            std::memcpy(reinterpret_cast<void*>(address+0x28),&kAimRange,4);
            std::memcpy(reinterpret_cast<void*>(address+0x44),&noObject,4);
            std::memcpy(reinterpret_cast<void*>(address+0x48),&noObject,4);
            unsigned char cadence[3]{};std::memcpy(cadence,reinterpret_cast<void*>(address+8),3);
            // Native segment alternates static/dynamic work via +8/+9/+A.
            // Independent controller rays need both sets on every query;
            // restore cadence afterwards for the owner's normal update.
            const unsigned char allGeometry[3]{1,1,0};
            std::memcpy(reinterpret_cast<void*>(address+8),allGeometry,3);
            ++rays;
            originalSegment(segment);
            std::memcpy(reinterpret_cast<void*>(address+8),cadence,3);
            if(Read(address+0x2C,next.world[hand])&&Finite(next.world[hand],3)){
                next.validMask|=1u<<hand;
                uintptr_t hitObject=0;DWORD misses=3;
                if(Read(address+0x48,hitObject)&&hitObject&&Read(address+0xC,misses)&&!misses&&
                   LaserUpgrade(weapons[hand]))next.laserMask|=1u<<hand;
            }
        };
        if(valid[0]&&valid[1]) {
            // Run both queries inside the native owner's collision exclusion,
            // then leave only the primary right-hand metadata in game state.
            unsigned char saved[0x4C]{};std::memcpy(saved,segment,sizeof(saved));
            calculate(0);std::memcpy(segment,saved,sizeof(saved));
        }
        if(valid[1])calculate(1);
        else if(valid[0])calculate(0);
        else originalSegment(segment);
        AcquireSRWLockExclusive(&reticleLock);reticles=next;ReleaseSRWLockExclusive(&reticleLock);
        return;
    }
    originalSegment(segment);
}

// Left-only weapons bypass the native right-hand aim update. Refresh their
// purchased laser on the animation thread, using the same COLI and owner
// exclusion as 62F4B0. The renderer never calls engine geometry functions.
struct LaserCollision {
    float origin[3]{},delta[3]{},point[3]{},fraction=1;
    unsigned metadata[5]{};unsigned ref=0;
    float triangle[9]{};unsigned char enabled=1,padding[3]{};
};
static_assert(sizeof(LaserCollision)==0x68&&offsetof(LaserCollision,ref)==0x3C,"COLI ABI");
void RefreshLeftLaser(const Frame& source) {
    if(!(source.firearmMask&1u)||!Fresh(source,0))return;
    const auto weapon=Weapon(source.player,0);
    if(!weapon||!LaserUpgrade(weapon)){
        AcquireSRWLockExclusive(&reticleLock);leftSurface={};ReleaseSRWLockExclusive(&reticleLock);return;
    }
    const DWORD now=GetTickCount();
    uintptr_t sys=0,engine=0,root=0,method=0,geometry=0;
    unsigned flags=0;
    if(!Read(GameAddress::At(executable,0x420820),sys)||!sys||!Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||
       !Read(engine+0x90,root)||!root||!Virtual(root,0x264/4,method)||
       !Read(source.player+4,geometry)||!geometry||!Read(geometry+0x3C,flags))return;
#if !defined(HANDS_AIM_TEST)
    if(method!=GameAddress::At(executable,0xFD330))return;
#endif
    LaserCollision collision{};float end[3]{};
    if(!Point(source,0,weapon,end,collision.origin))return;
    for(unsigned a=0;a<3;++a)collision.delta[a]=end[a]-collision.origin[a];
    using CollisionFn=bool(__thiscall*)(void*,LaserCollision*,int,int,int,bool,bool);
    AimExclusion exclusion(source.player,weapon,Weapon(source.player,1));
    const bool hit=reinterpret_cast<CollisionFn>(method)(reinterpret_cast<void*>(root),&collision,0,2,-1,true,true);
    LaserSurface next{};next.player=source.player;next.weapon=weapon;next.tick=now;next.queried=true;
    // The native boolean is the collision result. Static world hits need not
    // expose an item/actor REF. A miss never reuses the previous surface.
    next.hit=hit&&std::isfinite(collision.fraction)&&collision.fraction>=0&&collision.fraction<=1&&Finite(collision.point,3);
    if(next.hit)std::memcpy(next.point,collision.point,sizeof(next.point));
    AcquireSRWLockExclusive(&reticleLock);leftSurface=next;ReleaseSRWLockExclusive(&reticleLock);
}

bool Signature(uintptr_t rva, const unsigned char* signature, SIZE_T count) {
    unsigned char actual[24]{};
    return count <= sizeof(actual) && Read(GameAddress::At(executable,rva),actual,count) &&
        GameSignature::Match(rva,actual,signature,count);
}
bool Basis(const float matrix[9]) {
    if (!Finite(matrix,9)) return false;
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned j = 0; j < 3; ++j) {
            float dot = 0;
            for (unsigned axis = 0; axis < 3; ++axis)
                dot += matrix[3*i+axis]*matrix[3*j+axis];
            if (std::fabs(dot-(i == j ? 1.f : 0.f)) > .002f) return false;
        }
    return true;
}
bool StoredAttachment(uintptr_t player,unsigned hand,unsigned bone,AttachedGeometry& output) {
    uintptr_t modifier=0;unsigned count=0,reference=0;
    if(!Read(player+0x84,modifier)||!modifier||!Read(modifier+0x14,count)||count>12||
       !Read(player+(hand?0x348:0x2C8)+0x60,reference)||!reference)return false;
    for(unsigned i=0;i<count;++i) {
        AttachedGeometry item{};
        if(!Read(modifier+0x18+i*sizeof(item),item))return false;
        if(item.reference==reference&&item.bone==bone&&Basis(item.basis)) {
            output=item;return true;
        }
    }
    return false;
}
struct ForegripPart {
    ForegripModel::Kind kind=ForegripModel::Kind::None;
    WeaponParts::Definition definition{};
    WeaponParts::Bone rest{};
};
struct ForegripCache {
    uintptr_t weapon=0,ground=0;
    std::uint32_t primitive=0,variant=0,renderedParts=0;
    ForegripPart frame{},handguard{},vertical{};
};
ForegripPart AssetForeEnd(const float (&center)[3],const float (&halfSize)[3],
                         ForegripModel::Kind kind=ForegripModel::Kind::Handguard) {
    ForegripPart part{};part.kind=kind;
    const float identity[]{0,0,1,0,1,0,1,0,0};
    std::memcpy(part.definition.center,center,sizeof(center));
    std::memcpy(part.definition.size,halfSize,sizeof(halfSize));
    std::memcpy(part.rest.basis,identity,sizeof(identity));
    return part;
}
ForegripPart ForeEndSection(float forward,float underside,float center,float halfWidth) {
    return AssetForeEnd({forward,underside+1.f,center},{1.f,1.f,halfWidth});
}
ForegripPart StockForeEnd(int type) {
    // These rigs store the visible fore-end in the same bone as the stock and
    // receiver. Use the lower surface and width of their rigid mesh sections
    // in Ground01 asset coordinates, independent of which hand drew the gun.
    switch(type){
    case 22:return ForeEndSection(38.f,6.61f,.14f,2.31f); // Air Rifle
    case 23:return ForeEndSection(36.f,5.57f,.01f,2.05f); // Enfield
    case 24:return ForeEndSection(26.f,.17f,.68f,2.21f); // FN2000
    case 25:return ForeEndSection(34.f,7.88f,.2f,1.55f); // M14, below the wooden shoulder of the fore-end.
    case 27:return ForeEndSection(32.f,4.94f,.67f,1.90f); // SG552
    case 29:return ForeEndSection(37.f,2.90f,0.f,1.64f); // Browning
    case 30:return ForeEndSection(45.f,6.56f,.18f,2.55f); // Dragunov
    case 31:return ForeEndSection(38.f,2.68f,.69f,2.64f); // Sako TRG
    case 32:return ForeEndSection(29.f,5.75f,.45f,2.33f); // SAF
    case 33:return ForeEndSection(34.f,7.13f,1.23f,2.34f); // MP5
    default:return {};
    }
}
void ReadForegrip(unsigned hand,uintptr_t weapon,int type,std::uint32_t variant,
                  const std::uint32_t* visible,unsigned count,const float grip[3],
                  const float rootBasis[9],const float rootPosition[3],const float axes[9],float reach,ForegripModel& output) {
    using Kind=ForegripModel::Kind;
    if(!std::isfinite(reach)||reach<18.f||reach>150.f)return;
    uintptr_t ground=0,locator=0;std::uint32_t primitive=0;
    if(!Read(weapon+0x124,ground)||!ground||!Read(ground+4,locator)||!locator||!Read(locator+0x68,primitive)||!primitive)return;
    std::uint32_t renderedParts=0;
    if(type==5){
        // The render modifier stores hidden skeleton indices. The upgrade
        // list stores bone IDs and may describe a different assembly.
        uintptr_t modifier=0;
        std::uint16_t bones=0;
        std::uint32_t hidden=0;
        if(Read(ground+0x84,modifier)&&modifier&&Read(modifier+0x10,bones)&&bones>1&&bones<32&&
           Read(modifier+4,hidden))renderedParts=~hidden&((1u<<bones)-1);
    }
    static thread_local ForegripCache caches[2];
    auto& cache=caches[hand];
    if(cache.weapon!=weapon||cache.ground!=ground||cache.primitive!=primitive||cache.variant!=variant||
       cache.renderedParts!=renderedParts){
        WeaponParts::Model model{};
        if(!WeaponParts::InspectMechanism(executable,ground,[](auto at,auto& value){return Read(at,value);},model))return;
        ForegripCache next{weapon,ground,primitive,variant,renderedParts};
        constexpr unsigned stock=1,shortBarrel=2;
        unsigned smgBarrels=0,selectedSmgBarrels=0,renderedSmgBarrels=0;
        for(unsigned i=1;i<model.count;++i){
            WeaponParts::Definition part{};
            if(!Read(model.definitions+i*sizeof(part),part)||!std::memchr(part.name,0,sizeof(part.name)))return;
            ForegripPart* destination=nullptr;Kind kind=Kind::None;
            const bool active=type<2||type>7||(variant&&std::find(visible,visible+count,part.id)!=visible+count);
            if(i==model.frame){destination=&next.frame;kind=Kind::Frame;}
            // The M4 rear grip is _01/198. Only the purchased forward grip _02/206 is a support.
            else if(active&&type==6&&part.id==206&&!std::strcmp(part.name,"w_bone_grip_02")){
                // Section through the centre of the actual gripping surface.
                // The full bone box includes the wider rail and slanted base.
                next.vertical=AssetForeEnd({31.6f,1.5f,.055f},{2.25f,1.25f,1.20f},Kind::Vertical);
            }else if(active&&(!std::strncmp(part.name,"w_bone_handguard",16)||!std::strcmp(part.name,"w_bone_forearm"))){
                destination=&next.handguard;kind=Kind::Handguard;
            }else if(active&&(type==7||type==26)&&part.id==160&&!std::strcmp(part.name,"w_bone_slide")){
                // The shotguns' pump is the same native widget on either barrel length.
                if(type==7)next.handguard=AssetForeEnd({39.46f,7.32f,.77f},{3.f,2.93f,3.12f});
                else next.handguard=AssetForeEnd({51.81f,5.13f,.50f},{3.f,2.88f,2.26f});
            }else if(active&&type==4){
                if(part.id==211&&!std::strcmp(part.name,"w_bone_grip_wood_01"))
                    next.handguard=ForeEndSection(33.f,5.10f,0.f,2.92f);
                if(part.id==212&&!std::strcmp(part.name,"w_bone_grip_wood_02"))
                    next.handguard=ForeEndSection(33.f,4.98f,0.f,2.94f);
            }else if(type==5){
                unsigned barrel=0;
                if(!std::strcmp(part.name,"w_bone_barrel_01"))barrel=stock;
                if(!std::strcmp(part.name,"w_bone_short_barrel"))barrel=shortBarrel;
                smgBarrels|=barrel;
                if(active)selectedSmgBarrels|=barrel;
                if(renderedParts&(1u<<i))renderedSmgBarrels|=barrel;
            }
            WeaponParts::Bone rest{};
            if(destination&&Read(model.rest+i*sizeof(rest),rest)&&WeaponParts::Finite(rest)&&Basis(rest.basis))
                *destination={kind,part,rest};
        }
        if(next.handguard.kind==Kind::None&&smgBarrels){
            unsigned barrel=selectedSmgBarrels?selectedSmgBarrels:smgBarrels;
            if(renderedSmgBarrels==stock||renderedSmgBarrels==shortBarrel)barrel=renderedSmgBarrels;
            if(barrel==stock)next.handguard=AssetForeEnd({35.f,12.80f,.84f},{4.f,.95f,1.20f});
            else if(barrel==shortBarrel)next.handguard=AssetForeEnd({32.f,12.63f,.84f},{3.f,1.11f,1.20f});
            // Both meshes share this part of the handguard.
            else next.handguard=AssetForeEnd({33.5f,12.69f,.84f},{2.f,1.0f,1.20f});
        }
        if(next.handguard.kind==Kind::None&&next.frame.kind==Kind::Frame)next.handguard=StockForeEnd(type);
        cache=next;
    }
    for(const auto* part:{&cache.vertical,&cache.handguard,&cache.frame}){
        if(part->kind==Kind::None)continue;
        const auto& d=part->definition;
        if(!Finite(d.center,3)||!Finite(d.size,3)||d.size[0]<=0||d.size[1]<=0||d.size[2]<=0)continue;
        float local[3]{},center[3]{},extentAxes[3][3]{};
        WeaponParts::Vector(d.center,part->rest.basis,local);
        for(unsigned a=0;a<3;++a)local[a]+=part->rest.position[a];
        WeaponParts::Vector(local,rootBasis,center);
        for(unsigned row=0;row<3;++row)WeaponParts::Vector(part->rest.basis+(2-row)*3,rootBasis,extentAxes[row]);
        ForegripModel candidate{};candidate.kind=part->kind;
        for(unsigned a=0;a<3;++a){
            const auto* axis=axes+(2-a)*3;
            for(unsigned k=0;k<3;++k)candidate.center[a]+=(center[k]+rootPosition[k]-grip[k])*axis[k];
            for(unsigned row=0;row<3;++row){
                float dot=0;for(unsigned k=0;k<3;++k)dot+=extentAxes[row][k]*axis[k];
                candidate.halfSize[a]+=std::fabs(dot)*d.size[row];
            }
        }
        if(!Finite(candidate.center,3)||!Finite(candidate.halfSize,3)||candidate.halfSize[0]>15.f)continue;
        if(candidate.kind!=Kind::Frame&&(candidate.center[2]<7.f||candidate.center[2]>reach-3.f))continue;
        output=candidate;return;
    }
}
void CaptureTrigger(unsigned hand,uintptr_t weapon,int reason) {
    int count=-1,state=-1;unsigned char chamber=0;
    Read(weapon+0x94,count);Read(weapon+0x4C,state);
    triggerChamber[hand]=Read(weapon+0x98,chamber)?chamber:-1;
    using TypeFn=int(__cdecl*)(void*);
    triggerType[hand]=reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(weapon));
    triggerCount[hand]=count;triggerState[hand]=state;triggerReason[hand]=reason;
}
} // namespace

bool ReadNativeLaserFrame(HandsNativeLaser::Frame& out){return NativeLaserFrame(out);}
bool ReadScopeRay(uintptr_t player,uintptr_t weapon,Ray& output){
    output={};const auto source=Current();
    if(!source.enabled||source.player!=player||!weapon)return false;
    for(unsigned hand=0;hand<2;++hand){
        // A rendered optic ray already contains the live controller delta.
        // Feeding it back into PublishView would apply that delta twice.
        if((source.scopeDerivedMask&(1u<<hand))||source.weapons[hand]!=weapon||!Fresh(source,hand))continue;
        uintptr_t data=0,currentPlayer=0;
        if(!Player(data,currentPlayer)||currentPlayer!=player||Weapon(player,hand)!=weapon||!Muzzle(weapon,output.origin))return false;
        std::memcpy(output.direction,source.hands[hand].direction,sizeof(output.direction));output.active=true;return true;
    }
    return false;
}

bool Install(uintptr_t exeBase) {
    if (installed.load()) return exeBase == executable;
    if (!exeBase) return false;
    executable = exeBase;
    IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS32 nt{};
    if (!Read(exeBase,dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        !Read(exeBase+dos.e_lfanew,nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        !GameProfile::HeaderMatches(nt)) {
        executable = 0; return false;
    }
    constexpr unsigned char setSignature[] = {0x8B,0x44,0x24,0x04,0xD9,0x40,0x04,0xD9,0x40,0x08,0x8B,0x00};
    constexpr unsigned char fireSignature[] = {0xA1,0x2C,0xBF,0x99,0x00,0x81,0xEC,0xC8,0x00,0x00,0x00,0x85,0xC0,0x53,0x55,0x56};
    constexpr unsigned char segmentSignature[] = {0x81,0xEC,0x80,0x00,0x00,0x00,0x56,0x8B,0xF1,0xD9,0x46,0x04};
    constexpr unsigned char scopeSignature[] = {0x8B,0x81,0x50,0x0B,0x00,0x00,0x85,0xC0,0x75,0x03,0x32,0xC0,0xC3};
    constexpr unsigned char leftSignature[] = {0x8B,0x81,0xC8,0x02,0x00,0x00,0x81,0xC1,0xC8,0x02,0x00,0x00};
    constexpr unsigned char rightSignature[] = {0x8B,0x81,0x48,0x03,0x00,0x00,0x81,0xC1,0x48,0x03,0x00,0x00};
    constexpr unsigned char startSignature[]={0x56,0x8B,0xF1,0x8B,0x06,0xC6,0x86,0xA0,0,0,0,0,0xFF,0x90,0xBC,0x02,0,0,0x85,0xC0};
    constexpr unsigned char endSignature[]={0x83,0xEC,0x08,0x56,0x8B,0xF1,0x8B,0x46,0x08,0x85,0xC0,0x0F,0x84,0xFE,0,0,0};
    constexpr unsigned char scopeCallSignature[] = {0xE8,0x87,0xD2,0x0D,0x00};
    constexpr unsigned char attachSignature[]={0x83,0xEC,0x38,0x53,0x8B,0xD9,0x83,0x7B,0x14,0x0C};
    constexpr unsigned char geometrySignature[]={0x8B,0x49,0x04,0xE9,0xE8,0xB5,0xF4,0xFF};
    constexpr unsigned char typeSignature[]={0x56,0x8B,0x74,0x24,0x08,0x85,0xF6,0x0F,0x84,0xB8,0,0,0,0x8B,0x06};
    constexpr unsigned char stateSignature[]={0x56,0x8B,0xF1,0x8B,0x46,0x4C,0x57,0x8B,0x7C,0x24,0x0C,0x3B,0xF8};
#if !defined(HANDS_AIM_TEST)
    constexpr unsigned char flagsSignature[]{0x8B,0x54,0x24,0x04,0x83,0xEC,0x18,0x55,0x56,0x8B,0xF1,0x8B,0x4C,0x24,0x28,0x85,0xD1,0x57};
    constexpr unsigned char collisionSignature[]{0x8B,0x41,0x04,0x8B,0x50,0x3C,0xC1,0xEA,0x0A,0xF6,0xD2,0x83,0xEC,0x50,0xF6,0xC2,0x01,0x75};
    if(!Signature(0x33FC0,flagsSignature,sizeof(flagsSignature))||
       !Signature(0xFD330,collisionSignature,sizeof(collisionSignature))){executable=0;return false;}
#endif
    const bool fireMatches = Signature(kFireRound,fireSignature,sizeof(fireSignature));
    if(!Signature(0x2186E0,typeSignature,sizeof(typeSignature))||
       !Signature(kWeaponState,stateSignature,sizeof(stateSignature))){executable=0;return false;}
    if (!Signature(0x6F6A0,attachSignature,sizeof(attachSignature)) ||
        !Signature(0xE5E40,geometrySignature,sizeof(geometrySignature)) ||
        !Signature(kSetTarget,setSignature,sizeof(setSignature)) ||
        !fireMatches ||
        !Signature(kSegment,segmentSignature,sizeof(segmentSignature)) ||
        !Signature(kScope,scopeSignature,sizeof(scopeSignature)) ||
        !Signature(0x114584,scopeCallSignature,sizeof(scopeCallSignature)) ||
        !Signature(kGetLeftWeapon,leftSignature,sizeof(leftSignature)) ||
        !Signature(kGetRightWeapon,rightSignature,sizeof(rightSignature)) ||
        !Signature(kFireStart,startSignature,sizeof(startSignature)) ||
        !Signature(0x10FBE0,endSignature,sizeof(endSignature))) {
        executable = 0; return false;
    }
    struct Hook { uintptr_t rva; void* detour; void** original; } hooks[] = {
        {kSetTarget,reinterpret_cast<void*>(&SetTarget),reinterpret_cast<void**>(&originalTarget)},
        {kFireRound,reinterpret_cast<void*>(&FireRound),reinterpret_cast<void**>(&originalFire)},
        {kFireStart,reinterpret_cast<void*>(&FireStart),reinterpret_cast<void**>(&originalFireStart)},
        {kSegment,reinterpret_cast<void*>(&CalculateSegment),reinterpret_cast<void**>(&originalSegment)},
        {kScope,reinterpret_cast<void*>(&InScope),reinterpret_cast<void**>(&originalScope)}
    };
    unsigned created = 0, enabled = 0;
    for (const auto& hook : hooks) {
        if (MH_CreateHook(reinterpret_cast<void*>(GameAddress::At(exeBase,hook.rva)),hook.detour,hook.original) != MH_OK) break;
        ++created;
    }
    constexpr unsigned hookCount=sizeof(hooks)/sizeof(hooks[0]);
    if (created == hookCount)
        for (const auto& hook : hooks) {
            if (MH_EnableHook(reinterpret_cast<void*>(GameAddress::At(exeBase,hook.rva))) != MH_OK) break;
            ++enabled;
        }
    if (enabled != hookCount) {
        for (unsigned i = 0; i < enabled; ++i) MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exeBase,hooks[i].rva)));
        for (unsigned i = 0; i < created; ++i) MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exeBase,hooks[i].rva)));
        executable = 0; return false;
    }
    installed.store(true);
    HandsNativeLaser::Install(exeBase,ReadNativeLaserFrame);
    return true;
}
void Publish(uintptr_t player, const Ray next[2], bool enabled, unsigned long capturedTick,unsigned fireMask,unsigned firearmMask,unsigned shotgunMask) {
    Frame value{};
    value.player = player; value.tick = capturedTick; value.enabled = enabled;
    value.handTick[0]=value.handTick[1]=capturedTick;
    value.fireMask=fireMask&3u;
    value.firearmMask=firearmMask&3u;
    value.shotgunMask=shotgunMask&3u;
    // Publish runs on the game thread. Keep a single marker if both native
    // weapon slots refer to the same long gun; the renderer only reads it.
    if(installed.load()&&enabled&&player){
        const auto left=(value.firearmMask&1u)?Weapon(player,0):0;
        const auto right=(value.firearmMask&2u)?Weapon(player,1):0;
        value.weapons[0]=left;value.weapons[1]=right;
        if(!left)value.firearmMask&=~1u;if(!right)value.firearmMask&=~2u;
        if(left&&left==right)value.firearmMask&=~1u;
        for(unsigned hand=0;hand<2;++hand)
            if((value.firearmMask&(1u<<hand))&&LaserUpgrade(value.weapons[hand]))value.laserUpgradeMask|=1u<<hand;
    }
    if (next) for (unsigned hand = 0; hand < 2; ++hand)
        if (ValidRay(next[hand])) value.hands[hand] = next[hand];
    AcquireSRWLockExclusive(&frameLock);Presses(value);frame = value;ReleaseSRWLockExclusive(&frameLock);
    if(!HandsNativeLaser::Installed())RefreshLeftLaser(value);
}
void Clear() {
    AcquireSRWLockExclusive(&frameLock);frame = {};frame.fireMask=0;ReleaseSRWLockExclusive(&frameLock);
    AcquireSRWLockExclusive(&reticleLock);leftSurface={};ReleaseSRWLockExclusive(&reticleLock);
}
void PublishTriggerMask(unsigned mask) {
    AcquireSRWLockExclusive(&frameLock);Frame next=frame;next.fireMask=mask&3u;Presses(next);frame=next;ReleaseSRWLockExclusive(&frameLock);
}
unsigned SuppressEmptyShieldTrigger(uintptr_t player,unsigned mask){
    if(!mask||!NativeHostageAction::HeldActor(executable,player,
        [](auto at,auto& value){return Read(at,value);}))return mask;
    // Do not send an empty press to either the movement controller's LMB
    // path or the direct weapon-state adapter. A real last round still fires.
    for(unsigned hand=0;hand<2;++hand)if(mask&(1u<<hand)){
        const auto weapon=Weapon(player,hand);
        int rounds=-1;
        if(weapon&&Read(weapon+0x94,rounds)&&rounds==0)mask&=~(1u<<hand);
    }
    return mask;
}
void UpdateTriggers(unsigned mask,unsigned dryMask,unsigned releasedMask) {
    if(!installed.load())return;
    const DWORD thread=GetCurrentThreadId();
    if(triggerThread&&triggerThread!=thread)return;
    triggerThread=thread;
    // The solved ray can precede this update's raw trigger edge. Publish the
    // safe-phase decision before FireStart reads it, so an edge isn't lost
    // against the previous animation pass's fireMask.
    PublishTriggerMask(mask);
    const Frame current=Current();
    uintptr_t data=0,player=0;
    static unsigned pressed=0;
    if(!Player(data,player)) {triggerPlayer=0;triggerHeld[0]=triggerHeld[1]=false;pressed=0;return;}
    if(player!=triggerPlayer) {triggerPlayer=player;triggerHeld[0]=triggerHeld[1]=false;triggerWeapons[0]=triggerWeapons[1]=0;pressed=0;}
    pressed&=~releasedMask;
    const auto click=dryMask&~pressed&3u;
    pressed|=mask|dryMask;
    if(click){
        using Play=BOOL(__cdecl*)();
        if(const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll"))
            if(const auto play=reinterpret_cast<Play>(GetProcAddress(reload,"BloodMoneyReload_PlayDryFire")))play();
    }
    for(unsigned hand=0;hand<2;++hand) {
        const auto weapon=Weapon(player,hand);
        if(weapon!=triggerWeapons[hand]) {triggerWeapons[hand]=weapon;triggerHeld[hand]=false;}
        const bool down=(mask&(1u<<hand))&&current.player==player&&Fresh(current,hand)&&weapon;
        if(triggerHeld[hand]&&!down&&weapon) {
            uintptr_t method=0;unsigned state=0;unsigned char reloading=1,chambering=1;
            unsigned char firing=1;
            if(hand==1&&Read(weapon+0x4C,state)&&state==1&&Read(weapon+0xA3,firing)&&!firing){
                // The regular input update can have already processed LMB-up.
                // Do not dispatch a second native end for that same release.
                triggerHeld[hand]=false;CaptureTrigger(hand,weapon,2);continue;
            }
            // SetState(1) ends the native firing state and clears its +A3 flag.
            // If Glacier has already moved into a reload/action, only cancel
            // the old burst; never force that new action back to idle.
            if(Virtual(weapon,151,method)&&method==GameAddress::At(executable,kWeaponState)&&
               Read(weapon+0x4C,state)&&state==8&&Read(weapon+0xA1,reloading)&&!reloading&&
               Read(weapon+0xA2,chambering)&&!chambering)
                reinterpret_cast<WeaponStateFn>(method)(reinterpret_cast<void*>(weapon),1,nullptr);
            else reinterpret_cast<FireRoundFn>(GameAddress::At(executable,0x10FBE0))(reinterpret_cast<void*>(weapon));
            ++triggerEnds[hand];CaptureTrigger(hand,weapon,2);
        }
        else if(down) {
            uintptr_t method=0,start=0;unsigned state=0;
            unsigned char reloading=1,chambering=1,firing=0;
            if(triggerHeld[hand]&&!(W2000(weapon)&&sniperPress[hand].serial!=current.press[hand])){
                unsigned mode=0;int count=0;unsigned char chamber=0;
                // The native input controller can idle the other gun while
                // its VR trigger stays down. Re-arm ONLY the native full-auto
                // mode (FireStart jump table entry 4), with live ammo/chamber.
                // Semi-auto/burst still require a genuine released trigger.
                if(W2000(weapon)||!Read(weapon+0xA8,mode)||mode!=4||!Read(weapon+0x4C,state)||state!=1||
                   !Read(weapon+0xA3,firing)||firing||!Read(weapon+0x94,count)||count<=0||
                   !Read(weapon+0x98,chamber)||!chamber)continue;
            }
            if(Virtual(weapon,151,method)&&method==GameAddress::At(executable,kWeaponState)&&
               Virtual(weapon,199,start)&&start==GameAddress::At(executable,kFireStart)&&
               Read(weapon+0xA1,reloading)&&!reloading&&Read(weapon+0xA2,chambering)&&!chambering&&
               Read(weapon+0x4C,state)&&Read(weapon+0xA3,firing)) {
                if(state==8&&firing){
                    // FireEnd is asynchronous. A new physical W2000 press can
                    // arrive while native state 8 still owns the old burst.
                    // Re-arm through FireStart only for an unconsumed press;
                    // adopting the old state here otherwise silently loses it.
                    if(W2000(weapon)){
                        const auto& used=sniperPress[hand];
                        if(used.player!=player||used.weapon!=weapon||used.serial!=current.press[hand]){
                            FireStart(reinterpret_cast<void*>(weapon),nullptr);
                            ++triggerStarts[hand];
                        }
                    }
                    // Native LMB can be polled before the safe-phase callback.
                    // Adopt that active burst explicitly, without depending on
                    // an undocumented second SetState call being harmless.
                    triggerHeld[hand]=true;CaptureTrigger(hand,weapon,5);continue;
                }
                // Exact native weapon/Silverballer path: SetState(8) owns the
                // firing flag, state and FireStart dispatch. Calling FireStart
                // alone leaves state idle and bypasses native action ownership.
                const bool accepted=reinterpret_cast<WeaponStateFn>(method)(reinterpret_cast<void*>(weapon),8,nullptr);
                CaptureTrigger(hand,weapon,accepted?1:4);
                if(!accepted){++rejected;continue;}
                ++triggerStarts[hand];
            }else {++rejected;CaptureTrigger(hand,weapon,3);continue;}
        }
        triggerHeld[hand]=down;
    }
}
bool PublishScopeAim(uintptr_t player,uintptr_t weapon,unsigned hand,const Ray& ray,unsigned long capturedTick){
    uintptr_t data=0,currentPlayer=0,camera=0,table=0;int mode=0;
    if(!installed.load()||hand>1||!weapon||!ValidRay(ray)||GetTickCount()-capturedTick>kMaximumAge||
       !Player(data,currentPlayer)||currentPlayer!=player||!Gameplay(data,player)||Weapon(player,hand)!=weapon||
       !Read(player+0xB50,camera)||!camera||!Read(camera,table)||table!=GameAddress::At(executable,0x38D99C)||
       !Read(camera+0xD0,mode)||mode!=3)return false;
    AcquireSRWLockExclusive(&frameLock);
    const bool valid=frame.enabled&&frame.player==player&&frame.weapons[hand]==weapon&&(frame.firearmMask&(1u<<hand));
    if(valid){frame.hands[hand]=ray;frame.handTick[hand]=capturedTick;frame.scopeDerivedMask|=1u<<hand;frame.scopeCamera[hand]=camera;++scopeAimRefreshes[hand];}
    ReleaseSRWLockExclusive(&frameLock);return valid;
}
bool Ready(unsigned hand) { return Fresh(Current(),hand); }
bool ScopedReady(uintptr_t player,unsigned hand) {
    const auto current=Current();
    return hand<2&&current.player==player&&(current.scopeDerivedMask&(1u<<hand))&&Fresh(current,hand);
}
#if defined(HANDS_AIM_TEST)
void SetCasingGuardForTests(BOOL (__cdecl* callback)(std::uint32_t,std::uint32_t)){casingGuardForTests=callback;}
#endif
BOOL __cdecl ReadReticles(CameraAim::Targets* output) {
    if(!output||output->bytes!=sizeof(*output)||output->version!=CameraAim::Version)return FALSE;
    CameraAim::Targets value{};
    LaserSurface surface{};
    AcquireSRWLockShared(&reticleLock);value=reticles;surface=leftSurface;ReleaseSRWLockShared(&reticleLock);
    if(GetTickCount()-value.tick>kMaximumAge)value.validMask=0;
    const Frame current=Current();
    // Native shared AimSegment updates and the private controller ray used
    // to overwrite each other. Laser ownership is now one private snapshot.
    if(surface.queried&&surface.player==current.player&&surface.weapon==current.weapons[0]&&
       GetTickCount()-surface.tick<=kMaximumAge&&Fresh(current,0)){
        value.laserMask&=~1u;
        if(surface.hit){std::memcpy(value.world[0],surface.point,sizeof(surface.point));value.validMask|=1u;value.laserMask|=1u;}
        if(static_cast<std::int32_t>(surface.tick-value.tick)>0)value.tick=surface.tick;
    }
    value.validMask&=current.firearmMask;
    value.laserMask&=value.validMask;
    for(unsigned hand=0;hand<2;++hand)if(!Fresh(current,hand)){value.validMask&=~(1u<<hand);value.laserMask&=~(1u<<hand);}
    if(value.validMask!=current.firearmMask){
        // Left-only/native hip-fire control need not run the shared collision
        // query. Keep a direction marker from the already solved ray; no
        // native geometry calls are made from the renderer's read-only bridge.
        for(unsigned hand=0;hand<2;++hand)if((current.firearmMask&(1u<<hand))&&!(value.validMask&(1u<<hand))&&Fresh(current,hand)){
            for(unsigned a=0;a<3;++a)value.world[hand][a]=current.hands[hand].origin[a]+current.hands[hand].direction[a]*kAimRange;
            value.validMask|=1u<<hand;
        }
        value.tick=current.tick;
    }
    // Native effect owns both dots now. Keep optional direction crosshairs,
    // but do not also draw a screen-space red square for the left hand.
    if(HandsNativeLaser::Installed())value.laserMask=0;
    value.validMask|=(current.laserUpgradeMask&value.validMask)<<CameraAim::LaserUpgradeShift;
    value.validMask|=(current.shotgunMask&value.validMask&3u)<<CameraAim::ShotgunShift;
    value.bytes=sizeof(value);value.version=CameraAim::Version;*output=value;
    return value.validMask?TRUE:FALSE;
}
GripStats SnapshotGrip() {
    return {{barrelAxis[0].load(),barrelAxis[1].load()},
            {gripResolved[0].load(),gripResolved[1].load()},
            {gripRejected[0].load(),gripRejected[1].load()}};
}
Stats Snapshot() {
    Stats value{installed.load(),targets.load(),rays.load(),shots.load(),rejected.load(),
                {handShots[0].load(),handShots[1].load()}};
    value.fireMask=Current().fireMask;
    for(unsigned hand=0;hand<2;++hand) {
        value.triggerStarts[hand]=triggerStarts[hand];value.triggerEnds[hand]=triggerEnds[hand];
        value.triggerType[hand]=triggerType[hand];value.triggerCount[hand]=triggerCount[hand];
        value.triggerState[hand]=triggerState[hand];value.triggerChamber[hand]=triggerChamber[hand];
        value.triggerReason[hand]=triggerReason[hand];
        value.scopeAimRefreshes[hand]=scopeAimRefreshes[hand];
    }
    return value;
}
bool ReadReloadAnimation(uintptr_t player,bool& active) {
    active=false;if(!installed.load()||!player)return false;bool known=false;
    for(unsigned hand=0;hand<2;++hand){
        const auto weapon=Weapon(player,hand);if(!weapon)continue;
        using TypeFn=int(__cdecl*)(void*);
        const int type=reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(weapon));
        if(!ItemPolicy::Firearm(type))continue;
        unsigned char reload=0,chamber=0;
        if(!Read(weapon+0xA1,reload)||!Read(weapon+0xA2,chamber))return false;
        known=true;active|=reload||chamber;
    }
    return known;
}
bool WeaponGrip(uintptr_t player, unsigned hand, float forward[3], float up[3],
                uintptr_t* outputWeapon, unsigned* attachmentBoneId,float* modelBasis,float* modelGrip,
                std::uint32_t* variant,float* reach,ForegripModel* foregrip,float* triggerGripOffset,int* weaponType) {
    if(foregrip)*foregrip={};
    if(triggerGripOffset)std::fill_n(triggerGripOffset,3,0.f);
    if(weaponType)*weaponType=0;
    const uintptr_t weapon = Weapon(player,hand);
    if (!weapon || !forward || !up || hand > 1) return false;
    uintptr_t mainGetter = 0, fireTransform = 0, muzzleGetter = 0;
    unsigned primitiveBone = 0;
    if (!Read(player+(hand ? 0x348 : 0x2C8)+0x68,primitiveBone) ||
        (primitiveBone != 31 && primitiveBone != 32) ||
        !Virtual(weapon,154,mainGetter) || !Virtual(weapon,182,fireTransform) ||
        !Virtual(weapon,183,muzzleGetter) ||
        !reinterpret_cast<GetGeometryFn>(muzzleGetter)(reinterpret_cast<void*>(weapon))) return false;
    using TypeFn=int(__cdecl*)(void*);
    const int type=reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(weapon));
    if(!ItemPolicy::Firearm(type))return false;
    unsigned count=0;std::uint32_t bones[20]{},variantId=0;
    if(variant||foregrip){
        if(type<2||type>7)variantId=WeaponGrip::Variant(nullptr,0);
        else if(Read(weapon+0x15C,count)&&count<=20&&(!count||Read(weapon+0x160,bones,count*sizeof(bones[0]))))
            variantId=WeaponGrip::Variant(bones,count);
    }
    if(!variantId)count=0;
    if(variant)*variant=variantId;
    const auto main=reinterpret_cast<GetGeometryFn>(mainGetter)(reinterpret_cast<void*>(weapon));
    if(!main)return false;
    AttachedGeometry attachment{};
    float grip[9]{},gripPosition[3]{},align[9]{}, alignPosition[3]{};
    if(!StoredAttachment(player,hand,primitiveBone,attachment)) {++gripRejected[hand];return false;}
    reinterpret_cast<GeometryTransformFn>(GameAddress::At(executable,0xE5E40))(main,grip,gripPosition);
    reinterpret_cast<TransformFn>(fireTransform)(reinterpret_cast<void*>(weapon),align,alignPosition);
    if(!Basis(grip))return false;
    // Invert the registered offset to recover the actual grip point in the
    // same item coordinates as the muzzle locator. Slot154's animated marker
    // position is not a new attachment point after the item has been equipped.
    float gripPoint[3]{};
    for(unsigned c=0;c<3;++c)for(unsigned i=0;i<3;++i)
        gripPoint[c]-=attachment.position[i]*attachment.basis[(2-c)*3+i];
    float localForward[3]{},localUp[3]{};int axis=-1;
    if(!HandsWeaponGrip::BarrelAxes(align,alignPosition,grip,gripPoint,localForward,localUp,&axis)) {
        ++gripRejected[hand];return false;
    }
    float length=0;
    if(reach||foregrip){float squared=0;for(unsigned a=0;a<3;++a)squared+=(alignPosition[a]-gripPoint[a])*(alignPosition[a]-gripPoint[a]);
        length=std::sqrt(squared);if(!std::isfinite(length)||length>150)length=0;}
    if(reach)*reach=length;
    if(modelGrip)std::memcpy(modelGrip,gripPoint,sizeof(gripPoint));
    if(modelBasis||foregrip||triggerGripOffset){
        const float axes[]{localForward[0],localForward[1],localForward[2],localUp[0],localUp[1],localUp[2],
            localUp[1]*localForward[2]-localUp[2]*localForward[1],localUp[2]*localForward[0]-localUp[0]*localForward[2],
            localUp[0]*localForward[1]-localUp[1]*localForward[0]};
        if(modelBasis)std::memcpy(modelBasis,axes,sizeof(axes));
        if(foregrip)ReadForegrip(hand,weapon,type,variantId,bones,count,gripPoint,grip,gripPosition,axes,length,*foregrip);
        if(triggerGripOffset&&type==22&&Finite(gripPosition,3)){
            // The Air Rifle's authored handle and registered wrist pivot
            // can differ. Move only the visual wrist to the handle marker.
            float delta[3]{},squared=0;
            for(unsigned a=0;a<3;++a){delta[a]=gripPosition[a]-gripPoint[a];squared+=delta[a]*delta[a];}
            if(squared<=100.f)for(unsigned row=0;row<3;++row)
                for(unsigned a=0;a<3;++a)triggerGripOffset[row]+=delta[a]*axes[(2-row)*3+a];
        }
    }
    // Use the immutable offset that AttachItem actually registered, rather
    // than recomputing GetMainMatPos against a moving left-hand model.
    for(unsigned i=0;i<3;++i) {
        forward[i]=up[i]=0;
        for(unsigned c=0;c<3;++c) {
            forward[i]+=localForward[c]*attachment.basis[(2-c)*3+i];
            up[i]+=localUp[c]*attachment.basis[(2-c)*3+i];
        }
    }
    barrelAxis[hand]=axis;++gripResolved[hand];
    if (outputWeapon) *outputWeapon = weapon;
    if (attachmentBoneId) *attachmentBoneId = primitiveBone;
    if (weaponType) *weaponType = type;
    return true;
}
} // namespace HandsAim
