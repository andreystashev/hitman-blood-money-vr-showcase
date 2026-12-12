#include "../../src/game_address.hpp"
#include "../../src/game_signature.hpp"
#include "body_grab.hpp"
#include "native_body_disposal.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <cstddef>
#if !defined(BODY_GRAB_TEST)
#include "MinHook.h"
#endif

static_assert(sizeof(void*)==4,"Native body grab must be x86");
namespace BodyGrab {
namespace {
using ResolveFn=std::uintptr_t (__cdecl*)(std::uint32_t);
using RefFn=std::uint32_t (__thiscall*)(void*);
using PinFn=bool (__thiscall*)(void*,int,const float*);
using UnpinFn=void (__thiscall*)(void*,int);
using ActivateFn=bool (__thiscall*)(void*,bool,bool,bool);
std::uintptr_t executable=0;
ResolveFn resolve=nullptr;RefFn reference=nullptr;PinFn pin=nullptr;UnpinFn unpin=nullptr;
ActivateFn activate=nullptr;
UnpinFn unpinRagdoll=nullptr;
constexpr unsigned char kResolve[]={0xA1,0xC0,0xA0,0x8B,0,0x85,0xC0,0x75,1,0xCC,0x8B,0x44,0x24,4};
constexpr unsigned char kReference[]={0xA1,0xC0,0xA0,0x8B,0,0x85,0xC0,0x75,1,0xCC,0x51};
constexpr unsigned char kPin[]={0x8B,0x89,8,3,0,0,0x85,0xC9,0x74,5,0xE9,0xF1,0x1A,0x10,0,0x32,0xC0,0xC2,8,0};
constexpr unsigned char kUnpin[]={0x8B,0x89,8,3,0,0,0x85,0xC9,0x74,5,0xE9,0x21,0x10,0x10,0,0xC2,4,0};
constexpr unsigned char kUnpinRagdoll[]={0x8B,0x44,0x24,4,0x8D,4,0x80,0x8A,0x54,0x81,8};
constexpr unsigned char kActivate[]={0x83,0xEC,0x0C,0x56,0x8B,0xF1,0x8B,0x86,0x48,0x0A,0,0,0x85,0xC0,0x75,9,
    0xF6,0x86,0x49,0x0B,0,0,1,0x74,9};
template<class T> bool Read(std::uintptr_t at,T& value){SIZE_T n=0;return at&&ReadProcessMemory(
    GetCurrentProcess(),reinterpret_cast<const void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
template<std::size_t N> bool Signature(std::uintptr_t at,const unsigned char (&wanted)[N]){
    unsigned char actual[N]{};return Read(at,actual)&&GameSignature::MatchAddress(at,actual,wanted,N);
}
// ZEntityLocator updates its touch list after the frame's movement queue.
// The native routine checks the center both before and after walking the
// parent transforms. A locator moved out of the level can fail only the
// second check while it still has contacts from its previous position.
struct TouchLocator {
    float basis[9]{},position[3]{},center[3]{};
    std::uint32_t flags=0;
    float bounds[4]{};
    const TouchLocator* parent=nullptr;
};
static_assert(offsetof(TouchLocator,center)==0x30&&offsetof(TouchLocator,flags)==0x3C&&
    offsetof(TouchLocator,parent)==0x50,"Native touch locator layout");
using UpdateTouchFn=void (__thiscall*)(void*);
UpdateTouchFn updateTouch=nullptr,clearTouch=nullptr;
bool WithinTouchWorld(const float p[3]){
    constexpr double limit=1000000;
    return double(p[0])*p[0]+double(p[1])*p[1]+double(p[2])*p[2]<limit*limit;
}
bool ValidTouchCenter(const TouchLocator& locator){
    if(!WithinTouchWorld(locator.center))return false;
    if(!locator.parent)return true;
    float center[3]{locator.center[0],locator.center[1],locator.center[2]};
    unsigned depth=0;
    for(auto* part=&locator;part;part=part->parent){
        if(++depth>32)return false;
        const float x=center[0],y=center[1],z=center[2];
        for(unsigned a=0;a<3;++a){
            const float rotated=static_cast<float>(double(x)*part->basis[6+a]+
                double(y)*part->basis[3+a]+double(z)*part->basis[a]);
            center[a]=rotated+part->position[a];
        }
    }
    return WithinTouchWorld(center);
}
void __fastcall UpdateWorldTouch(TouchLocator* locator,void*){
    // Preserve the game's existing no-contact path for disabled locators.
    if((locator->flags&0x200C00)||ValidTouchCenter(*locator)){
        updateTouch(locator);
        return;
    }
    // The locator has left collision space. Use the engine's own contact
    // removal branch and leave the transform and movement queue untouched.
    if((locator->flags&0x40000)&&!(locator->flags&0x40000000))clearTouch(locator);
}
#if !defined(BODY_GRAB_TEST)
void InstallWorldTouchGuard(std::uintptr_t base){
    constexpr unsigned char updateEntry[]{0x81,0xEC,0x6C,0x02,0,0,0x57,0x8B,0xF9,0x8B,0x47,0x3C,0xF6,0xC4,0x40};
    constexpr unsigned char clearEntry[]{0x56,0x57,0x8B,0xF9,0xE8,0x97,0xDB,0xFF,0xFF};
    const auto update=GameAddress::At(base,0x33E00),clear=GameAddress::At(base,0x33BD0);
    unsigned char actualUpdate[sizeof(updateEntry)]{},actualClear[sizeof(clearEntry)]{};
    // The entry bytes contain only shared instructions and a local call.
    if(!Read(update,actualUpdate)||std::memcmp(actualUpdate,updateEntry,sizeof(updateEntry))||
       !Read(clear,actualClear)||std::memcmp(actualClear,clearEntry,sizeof(clearEntry)))return;
    auto* target=reinterpret_cast<void*>(update);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&UpdateWorldTouch),reinterpret_cast<void**>(&updateTouch))!=MH_OK)return;
    clearTouch=reinterpret_cast<UpdateTouchFn>(clear);
    if(MH_EnableHook(target)!=MH_OK){
        MH_RemoveHook(target);
        updateTouch=clearTouch=nullptr;
    }
}
#endif
bool Finite(const float p[3]){return std::isfinite(p[0])&&std::isfinite(p[1])&&std::isfinite(p[2]);}
float DistanceSquared(const float a[3],const float b[3]){
    float d=0;for(unsigned i=0;i<3;++i){const float v=a[i]-b[i];d+=v*v;}return d;
}
bool ReferencesReady(){std::uintptr_t table=0;return Read(GameAddress::At(executable,0x4BA0C0),table)&&table;}
bool Actor(std::uintptr_t actor){
    // RTTI ZHM3Actor vtable 796334, confirmed native drag methods. Derived
    // actors qualify only when these three methods have the same verified ABI.
    std::uintptr_t table=0,enabled=0,start=0,end=0,wake=0,unconscious=0;
    return actor&&Read(actor,table)&&table&&Read(table+0x6AC,enabled)&&enabled==GameAddress::At(executable,0x232330)&&
        Read(table+0x6E0,start)&&start==GameAddress::At(executable,0x23A090)&&Read(table+0x6E4,end)&&end==GameAddress::At(executable,0x234A20)&&
        Read(table+0x300,wake)&&wake==GameAddress::At(executable,0x237AC0)&&Read(table+0x560,unconscious)&&unconscious==GameAddress::At(executable,0x104A30);
}
bool Eligible(std::uintptr_t actor){
    unsigned char flags=0,state=0,special=0;std::uintptr_t owner=0;
    // 504A30: state2 unconscious; 63CAFB Die sets state0. State1 is awake
    // and state3 scripted sleeping: neither is turned into a ragdoll by grip.
    // A3D:20 adds native special constraints in 637AC0; leave those bodies alone.
    return Actor(actor)&&Read(actor+0x91C,owner)&&!owner&&Read(actor+0x5E2,state)&&(state==0||state==2)&&
        Read(actor+0xA3C,flags)&&(flags&0x10)&&Read(actor+0xA3D,special)&&!(special&0x20);
}
struct Body {std::uintptr_t actor=0,modifier=0,ragdoll=0,particles=0;};
bool Inspect(std::uintptr_t actor,Body& out,bool eligible){
    std::uintptr_t modifier=0,ragdoll=0,table=0,solver=0,particles=0,dragOwner=0,ragdollOwner=0;
    if(!Actor(actor)||!Read(actor+0x91C,dragOwner)||dragOwner||
       !Read(actor+0x84,modifier)||!modifier||!Read(modifier+0x308,ragdoll)||!ragdoll||
       !Read(ragdoll,table)||table!=GameAddress::At(executable,0x381CC0)||
       !Read(ragdoll+0x238,ragdollOwner)||ragdollOwner!=actor||
       !Read(ragdoll+0x148,solver)||!solver||!Read(solver+4,particles)||!particles)return false;
    if(eligible&&!Eligible(actor))return false;
    out={actor,modifier,ragdoll,particles};return true;
}
bool Point(const Body& body,int particle,float (&out)[3]){
    // Native 56DBB0: solver+4, particle stride34h, current point at+0Ch.
    return Read(body.particles+particle*0x34+0xC,out)&&Finite(out);
}
struct Held {
    Body body{};std::uint32_t ref=0;int particle=0;
    float offset[3]{},target[3]{};
    std::uint32_t poseTick=0;
    struct RenderPoint {float position[3]{};};
    StereoPose::Latch<RenderPoint> render;
};
Held held[2]{};bool armed[2]{},wasDown[2]{};
std::uintptr_t lastPlayer=0;
std::uint32_t lastGeneration=0,lastCalibration=0,lastTick=0;
std::atomic<std::uint32_t> mask{0},grabs{0},releases{0},rejected{0},updates{0},refs[2]{};
std::atomic<std::uintptr_t> actorObjects[2]{};
std::atomic<std::uint32_t> wakeAttempts{0},wakeFailures{0},noCandidate{0};
std::atomic<std::uint32_t> lastReleaseReason{0},poseHolds{0},leadLimited{0};
std::atomic<std::uint32_t> releaseReasons[16]{};
std::atomic<std::uint32_t> pinFailures[4]{},solverRefreshes{0},disposals{0},disposalRejected{0};
std::atomic<bool> disposalAvailable{false};std::uint32_t disposalQueryTick=0;
std::atomic<std::uint32_t> physicsRecoveries{0},leaseCleanups{0};
std::atomic<std::uint32_t> acquisitionActors{0},previewActors{0},physicsInspections{0},previewReuses{0};
struct PreviewBody {std::uintptr_t actor=0;std::uint32_t ref=0,tick=0;float points[5][3]{};unsigned count=0;bool sleeping=false;};
struct PreviewCache {std::uintptr_t player=0,data=0;std::uint32_t generation=0,calibration=0,cursor=0,count=0,lastTick=0;
    bool sampled=false;PreviewBody bodies[512]{};} previewCache;
bool Identity(const Held& h,Body& body){
    std::uintptr_t owner=0;
    return h.ref&&ReferencesReady()&&resolve(h.ref)==h.body.actor&&Inspect(h.body.actor,body,false)&&
        body.modifier==h.body.modifier&&body.ragdoll==h.body.ragdoll&&
        Read(body.ragdoll+0x238,owner)&&owner==body.actor;
}
bool OwnPin(const Held& h){
    unsigned char active=0;float target[3]{};
    // Native 570A60/56FFB0:16 pin slots of20bytes; counter is at144h.
    const auto slot=h.body.ragdoll+4+h.particle*20;
    return Read(slot+4,active)&&active&&Read(slot+8,target)&&Finite(target)&&
        DistanceSquared(target,h.target)<.0001f;
}
bool OwnLease(const Held& h){
    std::uintptr_t table=0,owner=0,dragOwner=0;
    return h.ref&&ReferencesReady()&&resolve(h.ref)==h.body.actor&&Actor(h.body.actor)&&
        Read(h.body.actor+0x91C,dragOwner)&&!dragOwner&&
        Read(h.body.ragdoll,table)&&table==GameAddress::At(executable,0x381CC0)&&
        Read(h.body.ragdoll+0x238,owner)&&owner==h.body.actor&&OwnPin(h);
}
bool ClearLease(const Held& h){
    if(!OwnLease(h))return false;
    // The modifier may already point at a different ragdoll, or none. Its
    // forwarding thunk would then leave the original VR constraint behind.
    unpinRagdoll(reinterpret_cast<void*>(h.body.ragdoll),h.particle);++leaseCleanups;return true;
}
void Release(unsigned hand,unsigned reason=1){
    auto& h=held[hand];if(!h.ref)return;
    if(reason<16)++releaseReasons[reason];
    // Re-resolve before every mutation, including release after a scene change.
    // A recycled ragdoll or a pin taken over by the game must never be touched.
    const bool owned=ClearLease(h);
    const auto releasedActor=h.body.actor;
    h={};refs[hand]=0;actorObjects[hand]=0;++releases;lastReleaseReason=reason;
    // Native EndDrag (634A64) restores the ordinary ragdoll solver policy
    // and keeps physics awake after removing pins. Unpin alone leaves the
    // player-drag tolerance in effect. Restore only after our last hand lets
    // this exact actor go; never disturb another hand or a native takeover.
    if(owned&&Eligible(releasedActor)&&held[1-hand].body.actor!=releasedActor)
        activate(reinterpret_cast<void*>(releasedActor),true,true,false);
}
float LimbScore(const Frame& frame,unsigned hand,const float point[3]){
    const auto& grip=frame.hands[hand];
    const float units=frame.unitsPerMeter;
    const float radius=std::clamp(frame.radiusMeters,.1f,.85f)*units;
    const float distance=DistanceSquared(point,grip.position);
    if(!std::isfinite(distance))return INFINITY;
    if(distance<radius*radius)return distance;
    // A standing hand can point down to a limb on the floor. Keep the extra
    // reach below the palm and narrow enough to choose among adjacent bodies.
    const float height=(grip.position[1]-point[1])/units;
    if(height<.25f||height>1.35f||distance>1.45f*1.45f*units*units)return INFINITY;
    const float length=std::hypot(grip.aim[0],grip.aim[1],grip.aim[2]);
    if(!std::isfinite(length)||length<.5f||grip.aim[1]>-.50f*length)return INFINITY;
    float along=0;
    for(unsigned a=0;a<3;++a)along+=(point[a]-grip.position[a])*grip.aim[a]/length;
    const float tolerance=.10f*units+along*.19f;
    const float side=std::max(0.f,distance-along*along);
    return along>0&&side<=tolerance*tolerance?distance+4*side:INFINITY;
}
bool NearestLimb(const Body& body,const Frame& frame,unsigned hand,float& best,Held& found){
    bool selected=false;
    constexpr int limbs[]={10,11,14,15}; // Native hand/foot particles (638C36).
    for(int particle:limbs){
        unsigned char pinned=0;float point[3]{};
        if(!Read(body.ragdoll+8+particle*20,pinned)||pinned||!Point(body,particle,point))continue;
        const float distance=LimbScore(frame,hand,point);
        if(distance>=best)continue;
        const auto ref=reference(reinterpret_cast<void*>(body.actor));
        if(!ref||resolve(ref)!=body.actor)continue;
        found={};found.body=body;found.ref=ref;found.particle=particle;
        for(unsigned a=0;a<3;++a){found.offset[a]=point[a]-frame.hands[hand].position[a];found.target[a]=point[a];}
        best=distance;selected=true;
    }
    return selected;
}
bool WorldPosition(std::uintptr_t actor,float (&point)[3]){
    // ZGEOM GetPos 4E68E0→4319F0: transform through base geometry +50 parents.
    std::uintptr_t geometry=0,visited[32]{};unsigned depth=0;point[0]=point[1]=point[2]=0;
    if(!Read(actor+4,geometry)||!geometry)return false;
    while(geometry){
        if(depth==32)return false;
        for(unsigned i=0;i<depth;++i)if(visited[i]==geometry)return false;
        visited[depth++]=geometry;
        float matrix[9]{},translation[3]{},next[3]{};std::uintptr_t parent=0;
        if(!Read(geometry,matrix)||!Read(geometry+0x24,translation)||!Read(geometry+0x50,parent))return false;
        for(unsigned a=0;a<3;++a)next[a]=point[0]*matrix[6+a]+point[1]*matrix[3+a]+point[2]*matrix[a]+translation[a];
        if(!Finite(next))return false;
        std::memcpy(point,next,sizeof(next));geometry=parent;
    }
    return true;
}
bool Nearest(std::uintptr_t data,const Frame& frame,unsigned hand,Held& found){
    std::uint32_t count=0;
    // Pool registration 507915 bounds count at512 and appends to data+C;
    // native iteration 53F606 uses exactly the same count+8 / array+C.
    if(!Read(data+8,count)||count>512||!ReferencesReady())return false;
    float best=INFINITY;
    Held sleeping{};float sleepDistance=4*frame.unitsPerMeter*frame.unitsPerMeter;
    std::uintptr_t actors[512]{};if(count&&!Read(data+0xC,actors))return false;
    for(std::uint32_t i=0;i<count;++i){
        std::uintptr_t actor=0;Body body{};
        actor=actors[i];++acquisitionActors;unsigned char state=1;
        if(!actor||actor==frame.player||!Read(actor+0x5E2,state)||(state!=0&&state!=2)||
           !Eligible(actor))continue;
        ++physicsInspections;
        const bool inspected=Inspect(actor,body,true);
        if(inspected){
            if(NearestLimb(body,frame,hand,best,found))continue;
            unsigned char active=1;
            // Inactive solvers can retain particles from an older pose. Use
            // the current actor position to nominate a wake, then recheck the
            // actual limb radius in Prepare after native activation.
            if(!Read(body.ragdoll+0x21B,active)||active)continue;
        }
        // Native sleeping bodies can return their entire ragdoll to the pool
        // (46F8CD). Wake only one nearby candidate, then demand an actual limb
        // inside the normal grab radius. Do not activate every scanned actor.
        std::uintptr_t modifier=0,ragdoll=0;float point[3]{};
        if(!Read(actor+0x84,modifier)||!modifier||!Read(modifier+0x308,ragdoll)||(!inspected&&ragdoll)||!WorldPosition(actor,point))continue;
        const float distance=DistanceSquared(point,frame.hands[hand].position);
        if(!std::isfinite(distance)||distance>=sleepDistance)continue;
        const auto ref=reference(reinterpret_cast<void*>(actor));if(!ref||resolve(ref)!=actor)continue;
        sleeping={};sleeping.ref=ref;sleeping.body=inspected?body:Body{actor,modifier,0,0};sleeping.particle=-1;sleepDistance=distance;
    }
    if(!found.ref)found=sleeping;
    return found.ref!=0;
}
bool Prepare(Held& candidate,const Frame& frame,unsigned hand){
    if(!ReferencesReady()||resolve(candidate.ref)!=candidate.body.actor||!Eligible(candidate.body.actor))return false;
    unsigned char active=0;
    const bool wasActive=candidate.body.ragdoll&&Read(candidate.body.ragdoll+0x21B,active)&&active;
    if(!wasActive)++wakeAttempts;
    // 637AC0→50C1C0→46F860, the same activation used by native drag update.
    // This rebuilds sleeping physics from the actor pose without StartDrag,
    // a player action, or a camera mode change. Use the player-drag solver
    // tolerance (46F91D), as native 638BFB does for a body held by Hitman.
    if(!activate(reinterpret_cast<void*>(candidate.body.actor),true,true,true)||
       resolve(candidate.ref)!=candidate.body.actor){++wakeFailures;return false;}
    Body current{};
    if(!Inspect(candidate.body.actor,current,true)||!Read(current.ragdoll+0x21B,active)||!active){++wakeFailures;return false;}
    float best=INFINITY;Held ready{};
    if(!NearestLimb(current,frame,hand,best,ready)){++noCandidate;return false;}
    candidate=ready;return true;
}
bool ReleaseActor(std::uint32_t ref){
    bool owned=false;
    for(unsigned h=0;h<2;++h)if(held[h].ref==ref){Body current{};
        if(!Identity(held[h],current)||!OwnPin(held[h])||!Eligible(current.actor))return false;owned=true;}
    if(!owned)return false;
    for(unsigned h=0;h<2;++h)if(held[h].ref==ref){Release(h,15);armed[h]=wasDown[h]=false;}
    mask=(held[0].ref?1u:0u)|(held[1].ref?2u:0u);
    return true;
}
bool ValidatePin(const Held& h,Body& current,float (&point)[3]){
    if(!Identity(h,current)){++pinFailures[0];return false;}
    if(!OwnPin(h)){++pinFailures[1];return false;}
    if(!Eligible(current.actor)){++pinFailures[2];return false;}
    if(!Point(current,h.particle,point)){++pinFailures[3];return false;}
    return true;
}
bool RecoverPhysics(Held& h,Body& current,float (&point)[3]){
    if(!h.ref||!ReferencesReady()||resolve(h.ref)!=h.body.actor||!Eligible(h.body.actor))return false;
    // Remove only the exact constraint leased by this hand, even if LOD or
    // sleep detached the actor's modifier from that physics object.
    if(OwnLease(h))ClearLease(h);
    if(!Inspect(h.body.actor,current,true)){
        std::uintptr_t modifier=0,ragdoll=0;
        // Only wake missing physics. An existing foreign/corrupt ragdoll is
        // not ours to reinitialize through the actor's forwarding method.
        if(!Read(h.body.actor+0x84,modifier)||!modifier||!Read(modifier+0x308,ragdoll)||ragdoll)return false;
        if(!activate(reinterpret_cast<void*>(h.body.actor),true,true,true)||resolve(h.ref)!=h.body.actor||
           !Inspect(h.body.actor,current,true))return false;
    }
    std::uintptr_t owner=0;unsigned char active=0;
    if(!Read(current.ragdoll+0x238,owner)||owner!=h.body.actor||
       !Read(current.ragdoll+8+h.particle*20,active)||active||!Point(current,h.particle,point))return false;
    // A foreign pin at the replacement slot is never overwritten. Rebind
    // at the actual particle; normal speed/tension limits move it thereafter.
    if(!pin(reinterpret_cast<void*>(current.modifier),h.particle,point))return false;
    h.body=current;h.render={};std::memcpy(h.target,point,sizeof(h.target));++physicsRecoveries;return true;
}
}

bool Initialize(std::uintptr_t base){
    if(executable)return executable==base;
    if(!base||!Signature(GameAddress::At(base,0xE5BE0),kResolve)||!Signature(GameAddress::At(base,0xE5BC0),kReference)||
       !Signature(GameAddress::At(base,0x6EF60),kPin)||!Signature(GameAddress::At(base,0x6EF80),kUnpin)||!Signature(GameAddress::At(base,0x16FFB0),kUnpinRagdoll)||!Signature(GameAddress::At(base,0x237AC0),kActivate))return false;
    if(!BodyDisposal::Initialize(base))return false;
    previewCache={};executable=base;resolve=reinterpret_cast<ResolveFn>(GameAddress::At(base,0xE5BE0));
    reference=reinterpret_cast<RefFn>(GameAddress::At(base,0xE5BC0));
    pin=reinterpret_cast<PinFn>(GameAddress::At(base,0x6EF60));unpin=reinterpret_cast<UnpinFn>(GameAddress::At(base,0x6EF80));
    unpinRagdoll=reinterpret_cast<UnpinFn>(GameAddress::At(base,0x16FFB0));
    activate=reinterpret_cast<ActivateFn>(GameAddress::At(base,0x237AC0));
#if !defined(BODY_GRAB_TEST)
    InstallWorldTouchGuard(base);
#endif
    return true;
}
void Tick(const Frame& frame){
    BodyDisposal::Configure(frame.disableNativeDrag,frame.player);
    const bool changed=lastPlayer!=frame.player||lastGeneration!=frame.generation||lastCalibration!=frame.calibration;
    std::uintptr_t data=0,player=0;
    const bool ready=executable&&frame.player&&frame.enabled&&frame.gameplay&&frame.focused&&
        std::isfinite(frame.unitsPerMeter)&&frame.unitsPerMeter>=10&&frame.unitsPerMeter<=1000&&
        std::isfinite(frame.radiusMeters)&&Read(GameAddress::At(executable,0x42083C),data)&&data&&
        Read(data+0xA40,player)&&player==frame.player;
    const auto elapsed=frame.tick-lastTick;
    // A missing or reversed sample must release the constraint rather than
    // pull a limb towards a controller from before the interruption. Unsigned
    // subtraction still accepts the ordinary GetTickCount wraparound.
    const bool gap=lastTick&&elapsed>100;
    const float dt=lastTick?std::min(elapsed*.001f,.05f):.01f;
    if(changed||!ready||gap){
        const unsigned reason=changed?13:!frame.enabled?8:!frame.gameplay?9:!frame.focused?10:gap?12:11;
        for(unsigned h=0;h<2;++h){Release(h,reason);armed[h]=wasDown[h]=false;}
    }
    lastPlayer=frame.player;lastGeneration=frame.generation;lastCalibration=frame.calibration;lastTick=frame.tick;
    if(!ready){mask=0;disposalAvailable=false;return;}
    std::uintptr_t activatedActor=0;
    for(unsigned hand=0;hand<2;++hand){
        const auto& input=frame.hands[hand];auto& h=held[hand];
        if(!input.down){Release(hand,4);armed[hand]=true;wasDown[hand]=false;continue;}
        if(!input.valid&&input.available&&h.ref&&frame.tick-h.poseTick<=100){
            Body current{};
            if(Identity(h,current)&&OwnPin(h)&&Eligible(current.actor)){++poseHolds;continue;}
        }
        if(!input.valid||!input.available||!Finite(input.position)){
            Release(hand,!input.available?3:2);armed[hand]=wasDown[hand]=false;continue;
        }
        const bool pressed=armed[hand]&&!wasDown[hand];wasDown[hand]=true;
        if(h.ref){
            Body current{};float point[3]{},target[3]{},next[3]{};
            if(!ValidatePin(h,current,point)&&!RecoverPhysics(h,current,point)){
                Release(hand,5);armed[hand]=false;continue;
            }
            // Native dragging calls 637AC0(true,true,isPlayer) every update,
            // including already-active bodies. A pin alone does not maintain
            // that activation/solver policy. Never rebuild or re-pin a foreign
            // constraint: verify the exact actor and pin again after the call.
            if(activatedActor!=current.actor){
                if(!activate(reinterpret_cast<void*>(current.actor),true,true,true)){
                    Release(hand,14);armed[hand]=false;continue;
                }
                activatedActor=current.actor;
            }
            if(!ValidatePin(h,current,point)&&!RecoverPhysics(h,current,point)){
                Release(hand,5);armed[hand]=false;continue;
            }
            // The same native ragdoll can rebuild its solver allocation while
            // its pin remains ours. Follow the current particles; release must
            // also unpin this exact ragdoll even when the old buffer changed.
            if(h.body.particles!=current.particles){h.body.particles=current.particles;++solverRefreshes;}
            // Preserve the native point on acquisition, then close the initial
            // reach offset at at most 1 m/s. Keeping that offset forever made a
            // wrist grabbed near the edge of the search radius float as much
            // as 45 cm away from the hand throughout dragging. The pin itself
            // retains its separate 3 m/s limit below, including both motions.
            const float offsetLength=std::hypot(h.offset[0],h.offset[1],h.offset[2]);
            const float remaining=offsetLength>0?std::max(0.f,1.f-frame.unitsPerMeter*dt/offsetLength):0.f;
            for(unsigned a=0;a<3;++a){h.offset[a]*=remaining;target[a]=input.position[a]+h.offset[a];}
            // Walking away from a heavy/collision-blocked body is tension,
            // not grip-up. The particle lead below bounds the actual native
            // target, even when the controller is much farther away.
            if(!Finite(target)){Release(hand,6);armed[hand]=false;continue;}
            const float step=std::sqrt(DistanceSquared(target,h.target));
            const float fraction=step>0?std::min(1.f,3.f*frame.unitsPerMeter*dt/step):1.f;
            for(unsigned a=0;a<3;++a)next[a]=h.target[a]+(target[a]-h.target[a])*fraction;
            // 570ACA..570AEC breaks a native pin after 20 updates when the
            // requested target leads its actual particle by more than 50 units.
            // Keep tension inside that limit instead of fighting the native
            // solver/collisions with an unreachable controller destination.
            const float lead=std::sqrt(DistanceSquared(next,point));
            const float maxLead=std::min(40.f,.4f*frame.unitsPerMeter);
            if(lead>maxLead){++leadLimited;for(unsigned a=0;a<3;++a)next[a]=point[a]+(next[a]-point[a])*maxLead/lead;}
            if(!pin(reinterpret_cast<void*>(current.modifier),h.particle,next)){
                Release(hand,7);armed[hand]=false;++rejected;continue;
            }
            std::memcpy(h.target,next,sizeof(next));h.poseTick=frame.tick;++updates;
        }else if(pressed){
            Held candidate{};
            const bool found=Nearest(data,frame,hand,candidate);if(!found)++noCandidate;
            if(found&&Prepare(candidate,frame,hand)&&pin(reinterpret_cast<void*>(candidate.body.modifier),candidate.particle,candidate.target)){
                h=candidate;h.poseTick=frame.tick;actorObjects[hand]=h.body.actor;refs[hand]=h.ref;++grabs;
            }else ++rejected;
        }
    }
    mask=(held[0].ref?1u:0u)|(held[1].ref?2u:0u);
    const auto bodyRef=held[0].ref?held[0].ref:held[1].ref;
    if(!bodyRef)disposalAvailable=false;
    else if(frame.hidePressed||frame.tick-disposalQueryTick>=150){
        disposalQueryTick=frame.tick;
        disposalAvailable=BodyDisposal::Available(frame.player,bodyRef);
        if(frame.hidePressed){
            if(BodyDisposal::Execute(frame.player,bodyRef,ReleaseActor))++disposals;else ++disposalRejected;
            mask=(held[0].ref?1u:0u)|(held[1].ref?2u:0u);if(!mask)disposalAvailable=false;
        }
    }
}
std::uint32_t OwnedMask(){return mask.load();}
bool Preview(const Frame& frame,Hint& out){
    out={};std::uintptr_t data=0,player=0;
    if(!executable||!frame.enabled||!frame.gameplay||!frame.focused||!Read(GameAddress::At(executable,0x42083C),data)||!data||
       !Read(data+0xA40,player)||player!=frame.player)return false;
    Held candidate{};float best=1e30f;
    for(unsigned h=0;h<2;++h){
        if(held[h].ref){candidate=held[h];break;}
    }
    if(!candidate.ref){
        auto& cache=previewCache;std::uint32_t count=0;
        if(!Read(data+8,count)||count>512||!ReferencesReady())return false;
        if(cache.player!=frame.player||cache.data!=data||cache.generation!=frame.generation||cache.calibration!=frame.calibration||cache.count!=count){
            cache={};cache.player=frame.player;cache.data=data;cache.generation=frame.generation;cache.calibration=frame.calibration;cache.count=count;}
        // One shared discovery pass even if a caller asks more than once for
        // this player frame. Real grip presses always use fresh Nearest above.
        if(!cache.sampled||cache.lastTick!=frame.tick){
            cache.sampled=true;cache.lastTick=frame.tick;
            for(unsigned n=0;n<std::min(count,32u);++n){
                const auto index=cache.cursor++%count;auto& entry=cache.bodies[index];entry={};++previewActors;
                std::uintptr_t actor=0;unsigned char state=1;float root[3]{};
                if(!Read(data+0xC+index*4,actor)||!actor||actor==frame.player||!Read(actor+0x5E2,state)||(state!=0&&state!=2)||!WorldPosition(actor,root))continue;
                bool nearby=false;for(const auto& hand:frame.hands)if(hand.valid&&hand.available&&
                    DistanceSquared(root,hand.position)<=16*frame.unitsPerMeter*frame.unitsPerMeter)nearby=true;
                if(!nearby||!Eligible(actor))continue;
                const auto ref=reference(reinterpret_cast<void*>(actor));if(!ref||resolve(ref)!=actor)continue;
                entry.actor=actor;entry.ref=ref;entry.tick=frame.tick;Body body{};++physicsInspections;
                if(Inspect(actor,body,true)){
                    for(int particle:{10,11,14,15}){unsigned char pinned=0;float point[3]{};
                        if(Read(body.ragdoll+8+particle*20,pinned)&&!pinned&&Point(body,particle,point))
                            std::memcpy(entry.points[entry.count++],point,sizeof(point));}
                    unsigned char active=1;if(Read(body.ragdoll+0x21B,active)&&!active)entry.sleeping=true;
                }else{std::uintptr_t modifier=0,ragdoll=0;
                    entry.sleeping=Read(actor+0x84,modifier)&&modifier&&Read(modifier+0x308,ragdoll)&&!ragdoll;}
                if(entry.sleeping)std::memcpy(entry.points[entry.count++],root,sizeof(root));
            }
        }else ++previewReuses;
        const PreviewBody* selected=nullptr;unsigned selectedHand=0;
        for(const auto& entry:cache.bodies){
            // Discovery can take sixteen frames in a full 512-actor pool.
            // Keep the cheap nomination long enough even at low frame rates;
            // exact REF/state/limb distance is checked again below every call.
            if(!entry.ref||frame.tick-entry.tick>1000)continue;
            for(unsigned h=0;h<2;++h)if(frame.hands[h].valid&&frame.hands[h].available)
                for(unsigned p=0;p<entry.count;++p){
                    const bool root=entry.sleeping&&p+1==entry.count;
                    const float distance=root?DistanceSquared(entry.points[p],frame.hands[h].position):LimbScore(frame,h,entry.points[p]);
                    if(distance<best&&(!root||distance<4*frame.unitsPerMeter*frame.unitsPerMeter)){
                        best=distance;selected=&entry;selectedHand=h;}}
        }
        if(selected&&resolve(selected->ref)==selected->actor&&Eligible(selected->actor)){
            Body body{};float freshBest=INFINITY;
            if(Inspect(selected->actor,body,true)&&NearestLimb(body,frame,selectedHand,freshBest,candidate)){}
            else if(selected->sleeping){float root[3]{};if(WorldPosition(selected->actor,root)&&
                DistanceSquared(root,frame.hands[selectedHand].position)<4*frame.unitsPerMeter*frame.unitsPerMeter){candidate.ref=selected->ref;candidate.body.actor=selected->actor;}}
        }
    }
    if(!candidate.ref||resolve(candidate.ref)!=candidate.body.actor||!Eligible(candidate.body.actor)||
       !WorldPosition(candidate.body.actor,out.position))return false;
    out.ref=candidate.ref;
    out.clothes=BodyDisposal::ClothesAvailable(frame.player,candidate.ref);
    return true;
}
bool IsBodyHeld(std::uintptr_t player,std::uint32_t ref,std::uint32_t now){
    if(!player||!ref||player!=lastPlayer||now-lastTick>100||!ReferencesReady())return false;
    std::uintptr_t data=0,live=0;
    if(!Read(GameAddress::At(executable,0x42083C),data)||!data||!Read(data+0xA40,live)||live!=player)return false;
    for(const auto& h:held)if(h.ref==ref&&OwnLease(h)&&Eligible(h.body.actor))return true;
    return false;
}
static bool GripEndpoint(std::uintptr_t player,unsigned hand,std::uint32_t now,float point[3],
                         std::uintptr_t* particles){
    if(!point||hand>1||!player||player!=lastPlayer||now-lastTick>100)return false;
    std::uintptr_t data=0,live=0;
    if(!Read(GameAddress::At(executable,0x42083C),data)||!data||!Read(data+0xA40,live)||live!=player)return false;
    const auto& h=held[hand];Body current{};float actual[3]{};
    if(!h.ref||now-h.poseTick>100||!Identity(h,current)||!OwnPin(h)||
       !Eligible(current.actor)||!Point(current,h.particle,actual))return false;
    if(particles)*particles=current.particles;
    std::memcpy(point,actual,sizeof(actual));return true;
}
bool GripPoint(std::uintptr_t player,unsigned hand,std::uint32_t now,float point[3]){
    return GripEndpoint(player,hand,now,point,nullptr);
}
bool RenderGripPoint(std::uintptr_t player,unsigned hand,std::uint32_t now,
                     StereoPose::Frame stereo,float point[3]){
    if(hand>1||!point)return false;
    auto& render=held[hand].render;
    Held::RenderPoint actual{};
    std::uintptr_t particles=0;
    if(!GripEndpoint(player,hand,now,actual.position,&particles)){
        if(player==lastPlayer)render={};
        return false;
    }
    stereo.enabled=stereo.enabled&&stereo.sameSimulation;
    render.Resolve(stereo,player,particles,now,actual);
    std::copy_n(actual.position,3,point);
    return true;
}
bool Dispose(std::uintptr_t player,std::uint32_t ref){
    if(player!=lastPlayer||!IsBodyHeld(player,ref,GetTickCount()))return false;
    const bool result=BodyDisposal::Execute(player,ref,ReleaseActor);
    if(result)++disposals;else ++disposalRejected;return result;
}
Stats Snapshot(){Stats result{grabs.load(),releases.load(),rejected.load(),updates.load(),mask.load(),{refs[0].load(),refs[1].load()},
    wakeAttempts.load(),wakeFailures.load(),noCandidate.load(),lastReleaseReason.load(),poseHolds.load(),leadLimited.load()};
    for(unsigned r=0;r<16;++r)result.releaseReasons[r]=releaseReasons[r].load();
    for(unsigned r=0;r<4;++r)result.pinFailures[r]=pinFailures[r].load();
    result.solverRefreshes=solverRefreshes;result.disposals=disposals;result.disposalRejected=disposalRejected;
    result.disposalAvailable=disposalAvailable;result.physicsRecoveries=physicsRecoveries;result.leaseCleanups=leaseCleanups;
    result.acquisitionActors=acquisitionActors;result.previewActors=previewActors;result.physicsInspections=physicsInspections;result.previewReuses=previewReuses;
    for(unsigned hand=0;hand<2;++hand)if(result.actorRefs[hand])result.actorObjects[hand]=actorObjects[hand].load();
    return result;}
}
