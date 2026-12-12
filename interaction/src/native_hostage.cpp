#include "../../src/runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/native_animation_sample.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include "native_hostage.hpp"
#include "native_elevator.hpp"
#include "hostage_fight_guard.hpp"
#include "../../src/native_hostage_action.hpp"
#include "../../src/options_bridge.hpp"
#include "throw_witness_logic.hpp"
#include "../../src/camera_anchor.hpp"
#include "../../src/hostage_recovery.hpp"
#include "../../src/hostage_back_grip.hpp"
#include "../../src/hostage_walk.hpp"
#include "../../src/body_heading.hpp"
#include "../../hands/src/hands_math.hpp"
#include "MinHook.h"
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cwchar>

static_assert(sizeof(void*)==4,"Native hostage ABI requires x86");
namespace NativeHostage {namespace {
namespace L=HostageLogic;
bool nativeMode=false,instantGrip=true;
using StartShieldFn=void(__thiscall*)(void*,void*);
using CreateActionFn=std::uintptr_t(__thiscall*)(void*,unsigned);
using QueueActionFn=void(__thiscall*)(void*,void*);
using ReleaseExecuteFn=bool(__thiscall*)(void*);
using ShieldMovementFn=void(__thiscall*)(void*);
ShieldMovementFn originalShieldMovement=nullptr,originalShieldReloadDown=nullptr;
using ShieldDirectionFn=void(__thiscall*)(void*,const float*,const float*,float*,float*);
ShieldDirectionFn originalShieldDirection=nullptr;
bool visualIdle=false,pairInputValid=false,movementValid=false;
bool pairLookTurn=false,followingLook=false;
L::V requestedLook{};
int pairStepClip=-1;unsigned pairVisualGait=0;
float requestedTurn=0;
L::V requestedMovement{};std::uint32_t movementTick=0,movementLogTick=0;
using RightItemFn=std::uintptr_t(__thiscall*)(void*);RightItemFn rightItem=nullptr;
using CleanupFn=void(__thiscall*)(void*);
using LeaveForcedCameraFn=void(__thiscall*)(void*);
StartShieldFn startShield=nullptr;CreateActionFn createAction=nullptr;QueueActionFn queueAction=nullptr;
ReleaseExecuteFn originalReleaseExecute=nullptr;CleanupFn releaseCleanup=nullptr;
StartShieldFn setShieldTarget=nullptr;
LeaveForcedCameraFn leaveForcedCamera=nullptr;
struct ReleaseAnchor {float basis[9]{},position[3]{};L::V navigation{};std::uintptr_t boid=0;};
struct ReleaseTicket {
    L::Actor actor{};
    std::uintptr_t hero=0,action=0;
    std::uint32_t requested=0;
    ReleaseAnchor anchor{};
    std::uintptr_t camera=0;
    bool fatal=false,cleanupDone=false,linked=false;
} releaseTicket;

std::uintptr_t executable=0;float scale=100;std::atomic<bool> installed{false},enabled{false};
bool configuredGrab=false;
std::atomic<DWORD> thread{0};L::Engine engine;Stats current{},published{};SRWLOCK lock=SRWLOCK_INIT;
std::atomic<unsigned> queries{0},querySignals{0};FILE* logFile=nullptr,*eventsFile=nullptr;
FILE*& EventLog(){return logFile?logFile:eventsFile;}
using ResolveFn=std::uintptr_t(__cdecl*)(unsigned);
using RefFn=unsigned(__thiscall*)(void*);
using SpeedFn=void(__thiscall*)(void*,float);
using StopFn=void(__thiscall*)(void*,unsigned char,int,bool);
using NotifyFn=void(__thiscall*)(void*,void*);
using DisarmFn=void(__thiscall*)(void*);
using PathEnabledFn=void(__thiscall*)(void*,bool);
using SetPoseFn=void(__thiscall*)(void*,const float*,const float*);
using TeleportFn=bool(__thiscall*)(void*,const float*);
using MessageFn=void(__thiscall*)(void*,unsigned,void*,void*);
using ActorFrameFn=void(__thiscall*)(void*);
ResolveFn resolve=nullptr;RefFn reference=nullptr;
StopFn stop=nullptr;
DisarmFn disarm=nullptr;
PathEnabledFn pathEnabled=nullptr;SetPoseFn setActorPose=nullptr;SpeedFn boidSpeed=nullptr;
TeleportFn teleportBoid=nullptr;
MessageFn originalMessage=nullptr;ActorFrameFn originalActorFrame=nullptr;
template<class T> bool ReadMemory(std::uintptr_t at,T& out){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&n)&&n==sizeof(out);}
template<class T> bool WriteMemory(std::uintptr_t at,const T& value){SIZE_T n=0;return at&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
bool Slot(std::uintptr_t object,unsigned slot,unsigned rva){std::uintptr_t table=0,p=0;return ReadMemory(object,table)&&table&&ReadMemory(table+slot,p)&&p==GameAddress::At(executable,rva);}
bool Prefix(unsigned rva,const char* text){const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    for(unsigned i=0;text[i*2];++i){unsigned char c=0;if(!ReadMemory(GameAddress::At(executable,rva)+i,c)||unsigned(c)!=GameSignature::Byte(rva+i,(digit(text[2*i])<<4)|digit(text[2*i+1])))return false;}return true;}
L::V Vector(const float p[3]){return {p[0],p[1],p[2]};}
void Store(L::V p,float out[3]){out[0]=p.x;out[1]=p.y;out[2]=p.z;}
struct Coli {float origin[3]{},delta[3]{},point[3]{},fraction=1;unsigned metadata[5]{},ref=0;float triangle[9]{};unsigned char enabled=1,pad[3]{};};
static_assert(sizeof(Coli)==0x68&&offsetof(Coli,ref)==0x3C,"Native collision ABI");
using CollisionFn=bool(__thiscall*)(void*,Coli*,int,int,int,bool,bool);
using NegateVectorFn=void(__thiscall*)(float*);
using ProjectileHitFn=void(__thiscall*)(void*,void*);
NegateVectorFn originalNegateVector=nullptr;
ProjectileHitFn originalProjectileHit=nullptr;
std::uintptr_t projectileNegateReturn=0;
thread_local std::uintptr_t pairedProjectileDirection=0;
using FlagsFn=void(__thiscall*)(void*,unsigned,unsigned);
CollisionFn collision=nullptr;FlagsFn flags=nullptr;
std::uintptr_t player=0,scene=0,data=0,viewScene=0;std::uint32_t now=0;
bool Scene(){std::uintptr_t live=0,sys=0,manager=0,root=0,refs=0;unsigned char paused=1;
    return executable&&ReadMemory(GameAddress::At(executable,0x4BA0C0),refs)&&refs&&ReadMemory(GameAddress::At(executable,0x42083C),data)&&data&&ReadMemory(data+0xA40,live)&&live==player&&
        ReadMemory(GameAddress::At(executable,0x420820),sys)&&sys&&ReadMemory(sys+GameLayout::SystemEngineOffset(),manager)&&manager&&ReadMemory(manager+0xBC,paused)&&!paused&&
        ReadMemory(manager+0x90,root)&&root&&(!scene||root==scene)&&Slot(root,0x264,0xFD330)&&((scene=root)!=0);}
bool Actor(std::uintptr_t object,bool awake=true){unsigned char state=0;float health=0;std::uintptr_t model=0,owner=0;
    return object&&object!=player&&Slot(object,0x120,0xE7770)&&Slot(object,0x590,0x1059F0)&&Slot(object,0x5C8,0x102460)&&
        Slot(object,0x5A4,0x105970)&&Slot(object,0x1F4,0x102A80)&&Slot(object,0x1EC,0x116870)&&
        ReadMemory(object+0x5E2,state)&&(!awake||state==1)&&ReadMemory(object+0x928,health)&&std::isfinite(health)&&(!awake||health>0)&&
        ReadMemory(object+0x91C,owner)&&(!owner||(nativeMode&&owner==player))&&ReadMemory(object+0x6C,model)&&model;
}
bool GroupFor(std::uintptr_t actor,std::uintptr_t& parent,std::uintptr_t& group){std::uintptr_t geometry=0,owned=0;
    return ReadMemory(actor+4,geometry)&&geometry&&ReadMemory(geometry+0x50,parent)&&parent&&
        ReadMemory(parent+0x60,group)&&group&&ReadMemory(group+4,owned)&&owned==parent&&
        (Slot(group,0x9C,0xEA7F0)||Slot(group,0x9C,0xE69A0))&&Slot(actor,0x548,0x116990);}
bool BoidPosition(std::uintptr_t boid,L::V& position){
    std::uintptr_t locator=0,navigation=0,table=0,relocate=0,track=0;float point[3]{};
    // ZHumanBoid::TeleportPosition calls the native navigation locator and
    // tracker. Verify both the boid ABI and its required objects before use.
    if(!Slot(boid,0x1C,0x186950)||!Slot(boid,0x18,0x186C30)||
       !ReadMemory(boid+0x18,locator)||!locator||!ReadMemory(boid+0xBC,navigation)||!navigation||
       !ReadMemory(navigation,table)||!table||!ReadMemory(table+0x18,relocate)||!ReadMemory(table+0x50,track)||
       relocate<GameAddress::At(executable,0x1000)||relocate>=GameAddress::At(executable,0x350000)||track<GameAddress::At(executable,0x1000)||track>=GameAddress::At(executable,0x350000)||
       !ReadMemory(boid+0x1C,point))return false;
    position=Vector(point)*(1/scale);return L::Finite(position);
}
bool Describe(unsigned ref,L::Actor& actor){const auto object=resolve(ref);if(!Actor(object))return false;
    float basis[9]{},root[3]{};std::uintptr_t model=0;
    if(!ReadActorWorldRoot(object,[](std::uintptr_t at,auto& out){return ReadMemory(at,out);},basis,root))return false;
    if(!ReadMemory(object+0x6C,model)||!model)return false;
    // Start with a standing contact in the verified actor world frame. The
    // acquisition path refines it only when the pose has usable bone data.
    const auto position=Vector(root)*(1/scale);
    if(!L::Finite(position))return false;
    actor={ref,object,model,scene,position,{-basis[0],0,-basis[2]},position,position};
    actor.head.y+=1.65f;actor.chest.y+=1.27f;return true;
}
void ReadContactPose(L::Actor& actor){
    std::uintptr_t lookup=0,bones=0;
    unsigned char head=0;
    int count=0;
    float headBone[12]{};
    if(!ReadMemory(actor.model+0xC,lookup)||!lookup||!ReadMemory(lookup+5,head)||head<2||
       !ReadMemory(actor.model+0x1FC,count)||count<=head||count>256||
       !ReadMemory(actor.model+0x294,bones)||!bones||!ReadMemory(bones+head*0x30,headBone))return;
    const auto offset=Vector(headBone+9)*(1/scale);
    if(!L::Finite(offset)||offset.y<.30f||offset.y>1.95f||L::Length(L::Flat(offset))>.95f)return;
    // The palette may temporarily contain local animation data. Only a
    // cumulative matrix may move contact horizontally away from the root.
    if(!HandsMath::Detail::Orthonormal(headBone,false)){
        if(offset.y<.34f||offset.y>=1.45f||L::Length(L::Flat(offset))>.70f)return;
        actor.head.y=actor.root.y+offset.y;
        actor.chest.y=actor.head.y-.28f;
        return;
    }
    const auto forward=actor.forward*(1/L::Length(actor.forward));
    const L::V right{-forward.z,0,forward.x};
    const auto world=[&](L::V local){
        return actor.root+right*local.x+L::V{0,local.y,0}-forward*local.z;
    };
    auto chest=L::Flat(offset)*.70f;
    chest.y=std::max(.30f,offset.y-.30f);
    unsigned char upper=0;
    float upperBone[12]{};
    if(ReadMemory(lookup+3,upper)&&upper>=2&&upper<head&&
       ReadMemory(bones+upper*0x30,upperBone)&&HandsMath::Detail::Orthonormal(upperBone,false)){
        const auto sample=Vector(upperBone+9)*(1/scale);
        const float separation=L::Length(offset-sample);
        if(L::Finite(sample)&&sample.y>=.28f&&sample.y<=offset.y+.12f&&
           L::Length(L::Flat(sample))<=.95f&&separation>=.12f&&separation<=.72f)chest=sample;
    }
    actor.head=world(offset);
    actor.chest=world(chest);
}
bool ReadUpperSpine(std::uintptr_t model,float& height,float& depth){
    std::uintptr_t lookup=0,parents=0,bones=0;
    int count=0;
    unsigned char middle=0,upper=0,parent=0;
    float bone[12]{};
    if(!ReadMemory(model+0xC,lookup)||!lookup||!ReadMemory(model+0x10,parents)||!parents||
       !ReadMemory(model+0x294,bones)||!bones||!ReadMemory(model+0x1FC,count)||count<4||count>256||
       !ReadMemory(lookup+2,middle)||!ReadMemory(lookup+3,upper)||middle<2||upper<=middle||upper>=count||
       !ReadMemory(parents+upper,parent)||parent!=middle||!ReadMemory(bones+upper*0x30,bone)||
       !HostageBackGrip::Finite(bone,12))return false;
    // This buffer can temporarily contain local quaternions. Read a height
    // only from a cumulative palette whose axes are orthonormal.
    for(unsigned row=0;row<3;++row)for(unsigned other=row;other<3;++other){
        float dot=0;
        for(unsigned a=0;a<3;++a)dot+=bone[row*3+a]*bone[other*3+a];
        if(std::fabs(dot-(row==other?1.f:0.f))>.12f)return false;
    }
    if(std::hypot(bone[9],bone[11])>.30f*scale)return false;
    height=bone[10]/scale;
    depth=bone[11]/scale; // The model's positive Z follows the actor's back axis.
    return true;
}
bool Clear(const L::Frame& f,const L::Actor& a,int hand){
    // Exclude only the hero for this synchronous cast; retain NPC/wall collision.
    std::uintptr_t geometry=0;unsigned bits=0;if(!ReadMemory(player+4,geometry)||!geometry||!ReadMemory(geometry+0x3C,bits))return false;
    const auto to=f.hands[hand].position;
    const auto visible=[&](L::V from,L::V end){
        if(L::Length(end-from)<.025f)return true;
        Coli hit{};Store(from*scale,hit.origin);Store((end-from)*scale,hit.delta);
        return !collision(reinterpret_cast<void*>(scene),&hit,0,2,-1,true,true)||hit.ref==a.ref||hit.fraction>.97f;
    };
    if(bits&2u)flags(reinterpret_cast<void*>(geometry),0,2u);
    bool clear=visible(f.eye,to);
    if(!clear&&L::LowContact(a)){
        const auto torso=L::ContactPoint(a,to);
        clear=visible(f.eye,torso)&&visible(to,torso);
    }
    if(bits&2u)flags(reinterpret_cast<void*>(geometry),2u,0);
    return clear;
}
L::Frame gripFrame{};
using PairOffsetFn=void(__thiscall*)(void*,float*);
PairOffsetFn originalPairOffset=nullptr;
// Match the native target from the offset helper to its exact SetPose call.
struct PairRoot {
    L::V position{},forward{};
    bool valid=false;
};
struct PairPlacement {std::uintptr_t actor=0;float* output=nullptr;PairRoot before{};} pairPlacement;
struct EntryRoot {std::uintptr_t geometry=0,parent=0;float basis[9]{},position[3]{};};
struct EntryAnchor {
    std::uintptr_t action=0,boid=0;
    std::uint32_t tick=0,linkedTick=0;
    bool linked=false;
    EntryRoot hero{},captive{};
    L::V navigation{};
};
ActorFrameFn originalPairedIK=nullptr,originalPairAlign=nullptr;
ReleaseExecuteFn originalGrabExecute=nullptr;
using PlayAnimationFn=std::uintptr_t(__thiscall*)(void*,std::uintptr_t,unsigned,float,float,float);
PlayAnimationFn originalPlayAnimation=nullptr;
struct FastEntry {
    std::uintptr_t action=0,heroClip=0,captiveClip=0;
    bool heroStarted=false,captiveStarted=false;
} fastEntry;
SetPoseFn originalPairPose=nullptr;
using MovementControlFn=void(__thiscall*)(void*,float*,float*,float*,float*);
MovementControlFn originalEntryMovement=nullptr;
using ClipByIdFn=std::uintptr_t(__thiscall*)(void*,unsigned);
ClipByIdFn originalClipById=nullptr;
using VoiceSlotFn=unsigned(__thiscall*)(void*,unsigned);
using SpeakingFn=bool(__thiscall*)(void*);
using PlaySpeechFn=unsigned(__thiscall*)(void*,unsigned,int);
VoiceSlotFn voiceSlot=nullptr;
SpeakingFn isSpeaking=nullptr;
PlaySpeechFn playSpeech=nullptr;
struct PairGripMotion {
    L::V desired{},positionCorrection{};
    float yaw=0,yawCorrection=0,wristYaw=0;
    std::uint32_t sampleTick=0,calibration=0;
    float stepLimit=0,yawStep=0;
    unsigned hand=0;
    bool tracking=false,initialized=false,blockedNavigation=false;
};
struct Lease {HostageWalk::Selector walk;CaptiveAnimation::Raise upper;std::uint32_t upperTick=0;HostageBackGrip::Contact contact;std::uint32_t offsetLogTick=0,poseLogTick=0,recoveryTick=0;bool floorReady=false,placementLogged=false;float floorOffset=0;L::Actor actor{};std::uintptr_t player=0,boid=0;
    std::uintptr_t parent=0,group=0;float oldBoidSpeed=1;
    ReleaseAnchor releaseAnchor{};std::uintptr_t releaseCamera=0;
    EntryAnchor entry{};
    PairGripMotion gripMotion{};
    L::V boidOffset{};
    float basis[9]{},position[3]{};
    bool releasing=false;
    std::uint32_t walkedAt=0;
    struct GrabVoice {
        bool done=false,nativeLine=false;
        std::uint32_t opened=0,poll=0,started=0;
        unsigned initialHandle=0,handle=0,attempts=0;
    } voice;
    std::uint32_t blockLogTick=0;
    bool avoidanceSaved=false,oldPathEnabled=false,frozen=false,confirmed=false;unsigned hand=0;
    std::uint32_t tick=0,entryTick=0;bool signalled=false;} lease;
struct PairQuery {
        std::uintptr_t geometry[2]{};unsigned masks[2]{};bool removed[2]{};
        bool Begin(std::uintptr_t hero,std::uintptr_t captive){
            const std::uintptr_t actors[]{hero,captive};
            for(unsigned h=0;h<2;++h){unsigned bits=0;
                if(!ReadMemory(actors[h]+4,geometry[h])||!geometry[h]||!ReadMemory(geometry[h]+0x3C,bits))return false;
                removed[h]=(bits&0x16u)!=0;if(removed[h]){masks[h]=bits&0x16u;flags(reinterpret_cast<void*>(geometry[h]),0,masks[h]);}
            }return true;
        }
        void Restore(){for(unsigned h=0;h<2;++h)if(removed[h]){flags(reinterpret_cast<void*>(geometry[h]),masks[h],0);removed[h]=false;}}
        ~PairQuery(){Restore();}
};
bool Same(const L::Actor& actor,bool awake){std::uintptr_t model=0;
    return lease.actor.ref==actor.ref&&lease.actor.object==actor.object&&lease.actor.scene==actor.scene&&
        resolve(actor.ref)==actor.object&&Actor(actor.object,awake)&&ReadMemory(actor.object+0x6C,model)&&model==actor.model;}
// A paused inventory can stop player ticks entirely. Protection follows the
// validated ownership lease, rather than expiring before the first resume tick.
bool HeldObject(void* object){return enabled&&thread==GetCurrentThreadId()&&(lease.signalled||lease.releasing)&&
    reinterpret_cast<std::uintptr_t>(object)==lease.actor.object&&Scene()&&Same(lease.actor,false);}
bool NativeOwned(){return NativeHostageAction::Owns(executable,player,[](std::uintptr_t at,auto& value){return ReadMemory(at,value);});}
bool LinkedPair(){
    // The action installs the exact target before the next interaction tick
    // marks the lease confirmed. Its first movement must use the VR roots too.
    return lease.signalled&&!lease.releasing&&lease.player==player&&Scene()&&Same(lease.actor,true)&&
        NativeHostageAction::HeldActor(executable,player,[](std::uintptr_t at,auto& value){return ReadMemory(at,value);})==lease.actor.object;
}
std::uintptr_t PlayerCamera(){
    std::uintptr_t camera=0,table=0;
    if(!ReadMemory(player+0xB50,camera)||!camera||!ReadMemory(camera,table)||
       table!=GameAddress::At(executable,0x38D99C))return 0;
    return camera;
}
bool ReadyCamera(std::uintptr_t camera){
    unsigned char ready=0,active=0;
    return ReadMemory(camera+0x21,ready)&&ready==5&&ReadMemory(camera+0xC4,active)&&active==1;
}
std::uintptr_t FirstPersonBeforeShield(){
    const auto camera=PlayerCamera();
    int mode=0,stack[4]{};unsigned char forced=0,toggle=0;
    return camera&&ReadyCamera(camera)&&ReadMemory(camera+0xD0,mode)&&mode==2&&ReadMemory(camera+0xD4,stack)&&
       !stack[0]&&!stack[1]&&!stack[2]&&!stack[3]&&ReadMemory(player+0xFF5,forced)&&!forced&&
       ReadMemory(player+0x104D,toggle)&&toggle==1?camera:0;
}
constexpr float CaptiveHalfWidth=.23f,CaptiveHalfDepth=.18f;
constexpr float CaptiveReach=.83f;
// Sweep at hip and chest height. A body sweep reaches past the root to the
// leading edge, so movement stops before the visible body hits the wall.
bool PairPathClear(L::V start,L::V target,float halfWidth=CaptiveHalfWidth,float leading=0){
    const auto path=L::Flat(target-start);
    const float distance=L::Length(path);
    if(!std::isfinite(distance))return false;
    if(distance<.00001f*scale)return true;
    const auto direction=path*(1/distance);
    const L::V side{direction.z,0,-direction.x};
    const auto heroRef=reference(reinterpret_cast<void*>(player));
    for(const float height:{.50f,1.20f}){
        for(const float sideSample:{-1.f,0.f,1.f}){
            if(halfWidth==0&&sideSample!=0)continue;
            const float lateral=sideSample*halfWidth;
            const auto origin=start+side*(lateral*scale)+L::V{0,height*scale,0};
            // A small skin keeps the side of the character clear of the jamb.
            const float length=distance+(leading+.025f)*scale;
            float advanced=0;
            bool clear=false;
            for(unsigned pass=0;pass<8;++pass){
                Coli hit{};
                Store(origin+direction*advanced,hit.origin);
                Store(direction*(length-advanced),hit.delta);
                if(!collision(reinterpret_cast<void*>(scene),&hit,0,0x16,-1,true,true)){
                    clear=true;break;
                }
                if(!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1||
                   (hit.ref!=lease.actor.ref&&hit.ref!=heroRef))return false;
                advanced+=(length-advanced)*hit.fraction+.01f*scale;
                if(advanced>=length){clear=true;break;}
            }
            if(!clear)return false;
        }
    }
    return true;
}
bool CaptivePathClear(L::V start,L::V target,L::V forward){
    const auto path=L::Flat(target-start);
    const float distance=L::Length(path);
    if(!std::isfinite(distance))return false;
    if(distance<.00001f*scale)return true;
    const float along=std::min(1.f,std::fabs((path.x*forward.x+path.z*forward.z)/distance));
    const float across=std::fabs((path.x*forward.z-path.z*forward.x)/distance);
    return PairPathClear(start,target,CaptiveHalfWidth,
        CaptiveHalfDepth*along+CaptiveHalfWidth*across);
}
bool PairFloor(L::V target,float captiveFloor,float heroFloor,float& height){
    Coli floor{};
    Store(target,floor.origin);
    floor.origin[1]=std::max(captiveFloor,heroFloor)+.65f*scale;
    floor.delta[1]=std::min(captiveFloor,heroFloor)-.70f*scale-floor.origin[1];
    // Use the same ground query as ordinary physical movement. The broader
    // obstruction mask can stop at a ragdoll or the top of loose furniture.
    if(!collision(reinterpret_cast<void*>(scene),&floor,0,2,-1,true,true)||
       !HostageBackGrip::Finite(floor.point,3)||!std::isfinite(floor.fraction)||
       floor.fraction<0||floor.fraction>1)return false;
    height=floor.point[1];
    return std::min(std::fabs(height-captiveFloor),std::fabs(height-heroFloor))<=.45f*scale;
}
bool ReadRoot(std::uintptr_t actor,float basis[9],float position[3]){
    return ReadActorWorldRoot(actor,[](std::uintptr_t at,auto& v){return ReadMemory(at,v);},basis,position);
}
constexpr float CaptiveLeadMeters=.55f;
bool PairForward(const float basis[9],L::V& forward){
    const float length=std::hypot(basis[0],basis[2]);
    if(!std::isfinite(length)||length<.25f)return false;
    forward={-basis[0]/length,0,-basis[2]/length};
    return true;
}
float HorizontalDot(L::V a,L::V b){return a.x*b.x+a.z*b.z;}
PairRoot ReadPairRoot(){
    PairRoot result{};
    float basis[9]{},position[3]{};
    if(ReadRoot(player,basis,position)&&PairForward(basis,result.forward)){
        result.position=Vector(position);
        result.valid=L::Finite(result.position);
    }
    return result;
}
L::V PairRight(L::V forward){return {forward.z,0,-forward.x};}
L::V PairWorld(L::V local,L::V forward){return PairRight(forward)*local.x+forward*local.z;}
float PairYaw(L::V forward){return std::atan2(forward.x,forward.z);}
L::V PairForward(float yaw){return {std::sin(yaw),0,std::cos(yaw)};}
void UpdatePairGrip(const L::Frame& frame){
    auto& motion=lease.gripMotion;
    const auto& hand=frame.hands[lease.hand];
    motion.stepLimit=motion.yawStep=0;
    if(!nativeMode||lease.entry.action||!LinkedPair()){
        motion.tracking=false;return;
    }
    // A stalled game frame can also age out the controller sample. Wait for
    // fresh geometry and input together, before considering a new origin.
    if(frame.pairPoseGap)return;
    if(!frame.pairInputValid||!hand.valid||!hand.down){
        motion.tracking=false;return;
    }
    const auto root=ReadPairRoot();
    float existingBasis[9]{},existingPosition[3]{};
    L::V facing{};
    if(!root.valid||!L::Finite(hand.position)||!ReadRoot(lease.actor.object,existingBasis,existingPosition)||
       !PairForward(existingBasis,facing)){motion.tracking=false;return;}
    const auto existing=L::Flat(Vector(existingPosition)-root.position)*(1/scale);
    const auto wrist=L::Flat(hand.position-root.position*(1/scale));
    auto direction=L::Flat(hand.direction);
    if(!L::Finite(direction)||L::Length(direction)<.25f)direction=L::Length(wrist)>.15f?wrist:facing;
    direction=direction*(1/L::Length(direction));
    const auto elapsed=frame.tick-motion.sampleTick;
    motion.sampleTick=frame.tick;
    const float currentYaw=PairYaw(facing);
    const float pointedYaw=PairYaw(direction);
    const bool recentered=motion.initialized&&motion.calibration!=frame.calibration;
    const bool starting=!motion.initialized||motion.hand!=lease.hand;
    if(recentered){
        motion.yawCorrection=BodyHeading::Wrap(currentYaw-pointedYaw);
        motion.positionCorrection=existing-wrist-facing*lease.contact.depth;
    }else if(motion.hand!=lease.hand){
        motion.positionCorrection={};motion.yawCorrection=0;
    }
    motion.initialized=motion.tracking=true;
    motion.hand=lease.hand;motion.calibration=frame.calibration;
    motion.yaw=BodyHeading::Wrap(pointedYaw+motion.yawCorrection);
    motion.wristYaw=std::clamp(BodyHeading::Wrap(motion.yaw-currentYaw),-.60f,.60f);
    auto target=wrist+PairForward(motion.yaw)*lease.contact.depth+motion.positionCorrection;
    const auto radial=L::Length(target)>.08f?target:existing;
    const auto distance=L::Length(radial);
    if(distance>.08f)target=radial*(std::clamp(distance,std::min(.34f,L::Length(existing)),CaptiveReach-.01f)/distance);
    motion.desired=target;
    if(starting||recentered||std::fabs(frame.turn)>HostageWalk::TurnDeadzone)return;
    motion.stepLimit=.00125f*std::min(elapsed,50u);
    motion.yawStep=.0037f*std::min(elapsed,50u);
}
struct PairGoal { L::V position{}; };
bool FindPairGoal(PairRoot before,PairRoot after,L::V start,L::V captiveForward,float captiveFloor,PairGoal& goal,
                  bool orbit=true,bool tracked=false){
    if(!before.valid||!after.valid)return false;
    const auto commit=[&](L::V target){
        if(!CaptivePathClear(start,target,captiveForward)||!PairFloor(target,captiveFloor,after.position.y,target.y))return false;
        goal.position=target;
        return true;
    };
    const auto offset=L::Flat(start-before.position);
    const auto translation=L::Flat(after.position-before.position);
    const auto travel=L::Length(translation);
    const L::V relative{HorizontalDot(offset,PairRight(before.forward)),0,HorizontalDot(offset,before.forward)};
    const auto rigid=after.position+(orbit?PairWorld(relative,after.forward):offset);
    const auto desired=after.position+after.forward*(CaptiveLeadMeters*scale);
    const auto adjustment=L::Flat(desired-rigid);
    const auto gap=L::Length(adjustment);
    // Keep the geometry separation the grab actually found. Move it toward
    // the normal formation only over traveled distance, never on entry or
    // while stationary. Both the predictor and commit check the same sweep.
    if(!tracked&&travel>.001f*scale&&gap>.001f*scale&&
       commit(rigid+adjustment*(std::min(gap,travel*.35f)/gap)))return true;
    if(commit(rigid))return true;
    // An already touching captive can stay in its existing pose just long
    // enough for the captor to back out. A fallback cannot drag it through a
    // wall, advance the captor toward it, rotate it, or stretch the grip far.
    const float away=L::Length(offset);
    if(travel<=.001f*scale||away<.001f||HorizontalDot(translation,offset)>-.75f*travel*away||
       (orbit&&HorizontalDot(before.forward,after.forward)<.99995f)||
       L::Length(L::Flat(start-after.position))>std::max(.70f*scale,away)+.001f*scale)return false;
    return commit(start);
}
bool FitPairGrip(PairRoot hero,L::V start,L::V captiveForward,float captiveFloor,PairGoal base,L::V retreat,PairGoal& goal){
    const auto& motion=lease.gripMotion;
    if(!motion.tracking||motion.stepLimit<=0||GetTickCount()-motion.sampleTick>100)return false;
    const auto delta=L::Flat(hero.position+motion.desired*scale-base.position);
    const auto distance=L::Length(delta);
    if(distance<.008f*scale)return false;
    const auto radial=L::Flat(base.position-hero.position);
    const float currentDistance=L::Length(radial);
    const float catchUp=1.f+std::clamp((currentDistance/scale-.72f)*4.f,0.f,.6f);
    const auto world=delta*(std::min(distance,motion.stepLimit*scale*catchUp)/distance);
    const float clearance=(lease.contact.depth+.06f)*scale;
    const auto outward=currentDistance>.001f?radial*(1/currentDistance):L::V{};
    const auto fit=[&](L::V move){
        if(L::Length(move)<.001f*scale)return false;
        if(currentDistance>.001f){
            const float inward=HorizontalDot(move,outward);
            move=move-outward*std::min(0.f,inward+std::max(0.f,currentDistance-clearance));
        }
        // During a deliberate retreat, let the wrist steer sideways or
        // farther back. It cannot pull the captive back into the obstacle.
        move=move-retreat*std::min(0.f,HorizontalDot(move,retreat));
        auto target=base.position+move;
        const auto separation=L::Flat(target-hero.position);
        const float candidateDistance=L::Length(separation);
        if(candidateDistance>std::max(CaptiveReach*scale,currentDistance)||
           candidateDistance+.005f*scale<std::min(.34f*scale,currentDistance)||
           L::Length(L::Flat(delta-move))>=distance||!CaptivePathClear(start,target,captiveForward)||
           !PairFloor(target,captiveFloor,hero.position.y,target.y)||std::fabs(target.y-base.position.y)>.14f*scale)return false;
        goal.position=target;return true;
    };
    for(const float fraction:{1.f,.5f,.25f})if(fit(world*fraction))return true;
    // A diagonal hand pull can hit the side of a doorway before the direct
    // retreat clears. Try each component with the same footprint and floor.
    const auto along=captiveForward*HorizontalDot(world,captiveForward);
    return fit(along)||fit(world-along);
}
void PlaceCaptiveHeading(const float base[9],L::V root,const float previous[9],PairGripMotion& motion,
                         std::uint32_t tick,float output[9]){
    std::memcpy(output,base,9*sizeof(float));
    L::V forward{};
    if(!PairForward(output,forward))return;
    float turn=0;
    if(motion.tracking&&tick-motion.sampleTick<=100){
        turn=std::clamp(BodyHeading::Wrap(motion.yaw-PairYaw(forward)),-motion.yawStep,motion.yawStep);
        motion.yawStep=0;
    }
    if(std::fabs(turn)>.0005f)BodyHeading::Compensate(output,-turn);
    L::V oldForward{},newForward{};
    if(!PairForward(previous,oldForward)||!PairForward(output,newForward)||
       std::fabs(BodyHeading::Wrap(PairYaw(newForward)-PairYaw(oldForward)))<.0005f)return;
    // Sweep the corners as the body turns, even when its root stays put.
    PairQuery query;
    if(query.Begin(player,lease.actor.object)){
        bool clear=true;
        for(const float side:{-CaptiveHalfWidth,CaptiveHalfWidth})for(const float depth:{-CaptiveHalfDepth,CaptiveHalfDepth}){
            const L::V corner{side,0,depth};
            clear=clear&&PairPathClear(root+PairWorld(corner,oldForward)*scale,root+PairWorld(corner,newForward)*scale,0);
        }
        if(clear)return;
    }
    std::memcpy(output,previous,9*sizeof(float));
}

bool EntryAction(std::uintptr_t action){
    std::uintptr_t owner=0,victim=0;unsigned id=0;
    return Slot(action,8,0x210E00)&&ReadMemory(action+4,id)&&id==NativeHostageAction::Grab&&
        ReadMemory(action+0x10,owner)&&owner==player&&ReadMemory(action+8,victim)&&victim==lease.actor.object;
}
bool ReadEntryRoot(std::uintptr_t actor,EntryRoot& root){
    std::uintptr_t owner=0;
    return ReadMemory(actor+4,root.geometry)&&root.geometry&&ReadMemory(root.geometry+0x60,owner)&&owner==actor&&
        ReadMemory(root.geometry+0x50,root.parent)&&ReadRoot(actor,root.basis,root.position);
}
void SaveEntryRoots(std::uintptr_t action){
    EntryAnchor anchor{};
    if(!ReadEntryRoot(player,anchor.hero)||!ReadEntryRoot(lease.actor.object,anchor.captive))return;
    std::uintptr_t boid=0;L::V point{};
    if(ReadMemory(lease.actor.object+0x3F4,boid)&&boid&&BoidPosition(boid,point)&&
       L::Length(L::Flat(point*scale-Vector(anchor.captive.position)))<.20f*scale){
        anchor.boid=boid;anchor.navigation=point;
    }
    anchor.action=action;anchor.tick=GetTickCount();lease.entry=anchor;
}
bool EntryValid(){
    auto& anchor=lease.entry;
    if(!anchor.action)return false;
    constexpr std::uint32_t handoffTime=160;
    const auto tick=GetTickCount();
    std::uintptr_t manager=0,action=0;unsigned actionId=0;
    if(!enabled||!nativeMode||thread!=GetCurrentThreadId()||!lease.signalled||lease.releasing||lease.player!=player||
       (anchor.linked?tick-anchor.linkedTick>handoffTime:tick-anchor.tick>2200)||!Scene()||!Same(lease.actor,true)||
       !ReadMemory(player+0x17C,manager)||!manager||!ReadMemory(manager+4,action)||
       (action&&!ReadMemory(action+4,actionId))){
        anchor={};return false;
    }
    if(actionId){
        if(anchor.linked||action!=anchor.action||!EntryAction(action)){anchor={};return false;}
    }else{
        std::uintptr_t captive=0;
        if(!ReadMemory(player+0x1050,captive)||captive!=lease.actor.object){anchor={};return false;}
        if(!anchor.linked){anchor.linked=true;anchor.linkedTick=tick;}
    }
    return true;
}
void StabilizeEntry(){
    if(!EntryValid())return;
    auto& anchor=lease.entry;
    // The native clip still advances its callbacks. Remove only the horizontal
    // displacement it adds while closing the paired pose, including the first
    // linked updates that can still consume an offset from the entry clip.
    const EntryRoot roots[]{anchor.hero,anchor.captive};
    const auto navigation=anchor.navigation;
    const auto boid=anchor.boid;
    EntryRoot live[2]{};
    const std::uintptr_t actors[]{player,lease.actor.object};
    bool moved[2]{};
    for(unsigned h=0;h<2;++h){
        const auto& saved=roots[h];
        if(!ReadEntryRoot(actors[h],live[h])||live[h].geometry!=saved.geometry||live[h].parent!=saved.parent){
            anchor={};return;
        }
        const auto delta=Vector(live[h].position)-Vector(saved.position);
        const float horizontal=L::Length(L::Flat(delta));
        // A large physics displacement or another floor invalidates this anchor.
        if(horizontal>.75f*scale||std::fabs(delta.y)>.16f*scale){anchor={};return;}
        moved[h]=horizontal>.005f*scale;
    }
    if(!moved[0]&&!moved[1])return;
    PairQuery check;
    if(!check.Begin(player,lease.actor.object)){anchor={};return;}
    for(unsigned h=0;h<2;++h)if(moved[h]&&!PairPathClear(Vector(live[h].position),Vector(roots[h].position)))return;
    check.Restore();
    if(moved[1]&&boid){
        std::uintptr_t b=0;L::V point{};
        if(ReadMemory(actors[1]+0x3F4,b)&&b==boid&&BoidPosition(b,point)&&L::Length(L::Flat(point-navigation))>.025f){
            float saved[3]{};Store(navigation*scale,saved);
            teleportBoid(reinterpret_cast<void*>(b),saved);
        }
    }
    for(unsigned h:{1u,0u})if(moved[h]){
        const float position[]{roots[h].position[0],live[h].position[1],roots[h].position[2]};
        setActorPose(reinterpret_cast<void*>(actors[h]),roots[h].basis,position);
    }
}
// ZPlayer saves MovementControl's output as its logical center before it
// updates the actual model root. Correct the same result, so the following
// movement frame cannot restore a stale horizontal pose from the grab clip.
void ApplyEntryMovement(void* object,float* basis,float* position,float* nextBasis,float* nextPosition,bool entryCall){
    const auto hero=reinterpret_cast<std::uintptr_t>(object);
    EntryRoot live{};
    const bool owned=entryCall&&hero==player&&thread==GetCurrentThreadId()&&EntryValid()&&ReadEntryRoot(hero,live)&&
        live.geometry==lease.entry.hero.geometry&&live.parent==lease.entry.hero.parent&&
        L::Length(L::Flat(Vector(live.position)-Vector(lease.entry.hero.position)))<.02f*scale&&
        std::fabs(live.position[1]-lease.entry.hero.position[1])<=.16f*scale&&
        L::Finite(Vector(position))&&L::Length(L::Flat(Vector(position)-Vector(live.position)))<=.75f*scale;
    const auto action=owned?lease.entry.action:0;
    if(owned){position[0]=live.position[0];position[2]=live.position[2];}
    originalEntryMovement(object,basis,position,nextBasis,nextPosition);
    if(action&&lease.entry.action==action&&L::Finite(Vector(nextPosition))&&
       L::Length(L::Flat(Vector(nextPosition)-Vector(position)))<=.75f*scale&&
       std::fabs(nextPosition[1]-position[1])<=.16f*scale){
        if(logFile&&L::Length(L::Flat(Vector(nextPosition)-Vector(position)))>.005f*scale)
            RuntimePaths::Print(logFile,"tick=%lu event=native-entry-motion linked=%d dx=%.2f dz=%.2f\n",
                GetTickCount(),lease.entry.linked,nextPosition[0]-position[0],nextPosition[2]-position[2]);
        nextPosition[0]=position[0];nextPosition[2]=position[2];
    }
}
void __fastcall EntryMovement(void* object,void*,float* basis,float* position,float* nextBasis,float* nextPosition){
    ApplyEntryMovement(object,basis,position,nextBasis,nextPosition,
        reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==GameAddress::At(executable,0x1290A6));
}
// 628050 first applies the original center-height correction to the new hero
// position, then passes that same stack vector and the integrated basis to SetPose.
void __fastcall PairOffset(void* object,void*,float* position){
    pairPlacement={};
    originalPairOffset(object,position);
    const auto movement=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t owner=0;
    if(!enabled||!nativeMode||thread!=GetCurrentThreadId()||!Slot(movement,0x48,0x228050)||
       !ReadMemory(movement+0x38,owner)||owner!=player||!LinkedPair())return;
    const auto& anchor=lease.entry;
    if(EntryValid()&&L::Length(L::Flat(Vector(position)-Vector(anchor.hero.position)))<=.75f*scale&&
       std::fabs(position[1]-anchor.hero.position[1])<=.16f*scale){
        position[0]=anchor.hero.position[0];position[2]=anchor.hero.position[2];
    }
    pairPlacement={lease.actor.object,position,ReadPairRoot()};
}
bool CommitPairPosition(std::uintptr_t actor,const float* basis,float* position,PairRoot beforeRoot){
    auto& motion=lease.gripMotion;
    const auto rejected=[&](const char* reason){
        motion.blockedNavigation=true;
        ++current.blockedMoves;
        const auto tick=GetTickCount();
        if(logFile&&tick-lease.offsetLogTick>=1000){
            lease.offsetLogTick=tick;
            RuntimePaths::Print(logFile,"tick=%lu event=paired-placement-blocked reason=%s hand=%u\n",tick,reason,lease.hand);
        }
        return false;
    };
    const auto heroFloor=Vector(position);
    L::V forward{};
    if(!L::Finite(heroFloor)||!PairForward(basis,forward))return rejected("native-transform");
    const PairRoot afterRoot{heroFloor,forward,true};
    float captiveBasis[9]{},captiveRoot[3]{};
    L::V captiveForward{};
    if(!ReadRoot(actor,captiveBasis,captiveRoot)||!PairForward(captiveBasis,captiveForward))return rejected("actor-root");
    std::uintptr_t boid=0;
    L::V before{},after{};
    if(!ReadMemory(actor+0x3F4,boid)||!boid||!BoidPosition(boid,before))return rejected("navigation-unavailable");
    if(!lease.floorReady){
        lease.floorOffset=std::clamp(captiveRoot[1]-before.y*scale,0.f,.3f*scale);
        lease.floorReady=true;
    }
    const float captiveFloor=captiveRoot[1]-lease.floorOffset;
    const auto start=Vector(captiveRoot);
    const float previousReach=L::Length(L::Flat(start-beforeRoot.position));
    PairQuery query;
    PairGoal placement{};
    if(!query.Begin(player,actor)||!FindPairGoal(beforeRoot,afterRoot,start,captiveForward,
        captiveFloor,placement,!pairLookTurn,motion.initialized))
        return rejected("obstacle-or-floor");
    PairGoal withGrip{};
    L::V retreat{};
    const auto heroTravel=L::Flat(heroFloor-beforeRoot.position);
    const float distance=L::Length(heroTravel);
    if(beforeRoot.valid&&distance>.001f*scale){
        const auto separation=L::Flat(start-beforeRoot.position);
        if(HorizontalDot(heroTravel,separation)<-.75f*distance*L::Length(separation))
            retreat=heroTravel*(1/distance);
    }
    const bool gripStep=FitPairGrip(afterRoot,start,captiveForward,captiveFloor,placement,retreat,withGrip);
    query.Restore(); // Restore collision and hit flags before native navigation.
    if(lease.avoidanceSaved)boidSpeed(reinterpret_cast<void*>(actor),0);
    const auto rollback=[&](){
        float previous[3]{};
        Store(before*scale,previous);
        teleportBoid(reinterpret_cast<void*>(boid),previous);
    };
    float goal[3]{};L::V projected{};
    const auto navigate=[&](PairGoal candidate,bool steering)->const char*{
        Store(candidate.position,goal);
        teleportBoid(reinterpret_cast<void*>(boid),goal);
        if(!BoidPosition(boid,after)){rollback();return "navigation-result-unavailable";}
        projected=after*scale;
        const auto requestedMotion=L::Flat(Vector(goal)-start);
        const auto actualMotion=L::Flat(projected-start);
        const float requestedDistance=L::Length(requestedMotion);
        if(!steering&&beforeRoot.valid&&requestedDistance>.001f*scale&&
           L::Length(L::Flat(heroFloor-beforeRoot.position))>.001f*scale&&
           HorizontalDot(actualMotion,requestedMotion)<.25f*requestedDistance*requestedDistance){
            rollback();return "navigation-stationary";
        }
        const float projection=L::Length(L::Flat(projected-Vector(goal)));
        if(projection>(steering?.005f:.02f)*scale){
            // Large navigation projections are useful on stairs, but a small
            // hand adjustment should never send the captive to another point.
            const float projectedReach=L::Length(L::Flat(projected-heroFloor));
            const float candidateReach=L::Length(L::Flat(Vector(goal)-heroFloor));
            const bool withinReach=projectedReach<=std::max(previousReach,CaptiveReach*scale)+.005f*scale;
            const bool followed=projectedReach<=std::max(previousReach,candidateReach)+.02f*scale;
            const bool usable=!steering&&projection<=.20f*scale&&withinReach&&followed&&query.Begin(player,actor)&&
                CaptivePathClear(start,projected,captiveForward)&&PairFloor(projected,captiveFloor,heroFloor.y,goal[1]);
            query.Restore();
            if(!usable){rollback();return "navigation-projection";}
        }
        return nullptr;
    };
    if(gripStep&&!navigate(withGrip,true)){
        motion.stepLimit=0; // Movement can be evaluated more than once per tracking sample.
        placement=withGrip;
    }else if(const auto* why=navigate(placement,false))return rejected(why);
    if(motion.blockedNavigation){
        // A stationary re-projection to the same floor does not prove the
        // captive can follow again. Wait for an actual displacement.
        const float moved=L::Length(L::Flat(projected-start));
        const float reach=L::Length(L::Flat(projected-heroFloor));
        if(moved>.001f*scale&&(reach<=.70f*scale||reach+.005f*scale<previousReach))
            motion.blockedNavigation=false;
    }
    // Navigation may retain the previous floor layer. Commit the same floor
    // to its current and goal coordinates, then place the model above it.
    WriteMemory(boid+0x20,goal[1]);WriteMemory(boid+0x2C,goal[1]);
    const float modelPosition[]{projected.x,goal[1]+lease.floorOffset,projected.z};
    float finalBasis[9]{},base[9]{};
    std::memcpy(base,motion.initialized||pairLookTurn?captiveBasis:basis,sizeof(base));
    if(motion.initialized&&!pairLookTurn&&beforeRoot.valid)
        BodyHeading::Compensate(base,-BodyHeading::Wrap(PairYaw(forward)-PairYaw(beforeRoot.forward)));
    PlaceCaptiveHeading(base,Vector(modelPosition),captiveBasis,motion,GetTickCount(),finalBasis);
    setActorPose(reinterpret_cast<void*>(actor),finalBasis,modelPosition);
    if(L::Length(L::Flat(Vector(modelPosition)-Vector(captiveRoot)))>.001f*scale)++current.directMoves;
    current.gripGap=motion.tracking?L::Length(L::Flat(heroFloor+motion.desired*scale-projected))/scale:0;
    Store({projected.x,goal[1],projected.z},position);
    // Native release can move the NPC back to the pair's shared origin.
    // Retain the most recent collision-checked model and navigation poses.
    auto& anchor=lease.releaseAnchor;
    std::memcpy(anchor.basis,finalBasis,sizeof(anchor.basis));
    std::memcpy(anchor.position,modelPosition,sizeof(anchor.position));
    anchor.navigation=Vector(position)*(1/scale);
    anchor.boid=boid;
    if(!lease.placementLogged&&logFile){
        lease.placementLogged=true;
        RuntimePaths::Print(logFile,"tick=%u event=native-paired-placement ref=%u hand=%u floorOffset=%.3f lead=%.3f\n",
            now,lease.actor.ref,lease.hand,lease.floorOffset/scale,L::Length(L::Flat(projected-heroFloor))/scale);
    }
    return true;
}
// Stock animations supply separation above the shared root. The VR pose uses
// a distinct NPC root, so apply its forward lead once at the paired call site.
bool PlacePair(std::uintptr_t actor,const float* basis,float* position,std::uintptr_t caller){
    if(caller!=GameAddress::At(executable,0x228110)||!enabled||!nativeMode||thread!=GetCurrentThreadId()||
       actor!=lease.actor.object||pairPlacement.actor!=actor||pairPlacement.output!=position||!LinkedPair())return false;
    const auto before=pairPlacement.before;
    pairPlacement={};
    // The following native goal write uses the same vector. On a blocked
    // placement it must preserve the old NPC floor and skip the stock teleport.
    if(!CommitPairPosition(actor,basis,position,before)){
        std::uintptr_t boid=0;L::V previous{};
        if(ReadMemory(actor+0x3F4,boid)&&boid&&BoidPosition(boid,previous))Store(previous*scale,position);
        else{
            float rootBasis[9]{},root[3]{};
            if(ReadRoot(actor,rootBasis,root))Store(Vector(root)-L::V{0,lease.floorOffset,0},position);
        }
    }
    return true;
}
void __fastcall PairPose(void* actor,void*,const float* basis,float* position){
    if(!PlacePair(reinterpret_cast<std::uintptr_t>(actor),basis,position,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))))
        originalPairPose(actor,basis,position);
}
// ZActor virtual +238 (63BCC0) rebuilds upper-body targets from the
// CAPTOR's model+298, including a second absolute root correction after the
// verified paired placement. Let the shared paired pose govern the VR hold.
// Use its exact ordinary-NPC disabled-target state for this owned grip only.
void __fastcall PairedIK(void* object,void*){
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    if(enabled&&nativeMode&&thread==GetCurrentThreadId()&&actor==lease.actor.object&&
       Slot(actor,0x238,0x23BCC0)&&LinkedPair()){
        const std::uint32_t disabled=0xC0000000u;
        WriteMemory(lease.actor.model+0x260,disabled);
        WriteMemory(lease.actor.model+0x270,disabled);
        WriteMemory(actor+0x9E0,std::uint32_t{0});
        ++current.skippedPairedIK;
        if(logFile&&GetTickCount()-lease.poseLogTick>=1000){lease.poseLogTick=GetTickCount();
            RuntimePaths::Print(logFile,"tick=%u event=back-grip-torso-unpinned ref=%u hand=%u\n",lease.poseLogTick,lease.actor.ref,lease.hand);}
        return;
    }
    originalPairedIK(object);
}
unsigned StepClip(std::uintptr_t actor,unsigned id,std::uintptr_t caller){
    if(caller<GameAddress::At(executable,0x227CC0)||caller>=GameAddress::At(executable,0x22802A)||!enabled||!nativeMode||thread!=GetCurrentThreadId()||
       actor!=lease.actor.object||!lease.confirmed||lease.releasing||!NativeOwned()||!Scene()||!Same(lease.actor,true)||
       !pairInputValid||!movementValid||pairStepClip<0||GetTickCount()-movementTick>100)return id;
    unsigned short ids[6]{};
    for(unsigned i=0;i<6;++i)if(!ReadMemory(GameAddress::At(executable,0x402CFC)+i*4,ids[i]))return id;
    bool walking=false;for(unsigned i=0;i<6;++i)walking=walking||id==ids[i];if(!walking)return id;
    return ids[pairStepClip]?ids[pairStepClip]:id;
}
std::uintptr_t __fastcall ClipById(void* object,void*,unsigned id){
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto clip=originalClipById(object,StepClip(actor,id,caller));
    if(thread==GetCurrentThreadId()&&fastEntry.action&&actor==lease.actor.object&&
       caller==GameAddress::At(executable,0x210EA9))fastEntry.captiveClip=clip;
    return clip;
}
// The native shield's speed setup assumes a gun in the RIGHT hand. Its
// animation-only limits can use the ordinary pistol values for mirrored VR
// holds; no item ownership or weapon getter is swapped globally.
void __fastcall ShieldMovement(void* object,void*){
    if(nativeMode&&thread==GetCurrentThreadId()&&(NativeOwned()||releaseTicket.hero==player||current.nativeActive)&&(!rightItem||!Slot(rightItem(reinterpret_cast<void*>(player)),0x25C,0x114C70))){
        WriteMemory(reinterpret_cast<std::uintptr_t>(object)+0x5C,.3f);
        WriteMemory(reinterpret_cast<std::uintptr_t>(object)+0x64,.3f);return;
    }
    originalShieldMovement(object);
}
// 524A50 applies seconds * 60 to the movement and angular inputs.
float NativeStepFactor(std::uintptr_t controller){
    float seconds=0;
    if(!ReadMemory(controller+0x4C,seconds)||seconds==0){
        std::uintptr_t system=0;
        if(!ReadMemory(GameAddress::At(executable,0x420820),system)||!ReadMemory(system+0x50,seconds))
            return 0;
    }
    return std::isfinite(seconds)&&seconds>0&&seconds<=.25f?seconds*60.f:0.f;
}
constexpr unsigned PairGaitOffsets[]{0x1B4,0x1D4,0x214,0x1F4};
float PairedWalkRate(std::uintptr_t controller,int gait,float fallback){
    // The stock direction routine scales the movement descriptor by 1.2.
    // Keep the paired stride and add ten percent to the corresponding pace.
    float rate=0;
    if(ReadMemory(controller+PairGaitOffsets[gait],rate)&&std::isfinite(rate)&&rate>0&&rate<=5)
        return rate*1.32f;
    return fallback*1.10f;
}
struct PairStep {
    L::V translation{};
    float turn=0;
    bool Moving()const{return std::hypot(translation.x,translation.z)>.005f;}
};
PairStep FitPairStep(std::uintptr_t controller,L::V hero,L::V forward,PairStep requested){
    float basis[9]{},root[3]{};
    const float factor=NativeStepFactor(controller);
    L::V captiveForward{};
    if(factor<=0||!ReadRoot(lease.actor.object,basis,root)||!PairForward(basis,captiveForward))return {};
    const auto start=Vector(root);
    const float floor=start.y-lease.floorOffset;
    PairQuery query;
    if(!query.Begin(player,lease.actor.object))return {};
    const auto clear=[&](PairStep step){
        const float angle=step.turn*factor;
        const float cosine=std::cos(angle),sine=std::sin(angle);
        const L::V rotated{forward.x*cosine+forward.z*sine,0,forward.z*cosine-forward.x*sine};
        const auto nextHero=hero+step.translation*factor;
        if(lease.gripMotion.blockedNavigation&&step.Moving()){
            const auto currentOffset=L::Flat(start-hero),nextOffset=L::Flat(start-nextHero);
            const float currentReach=L::Length(currentOffset),nextReach=L::Length(nextOffset);
            // Predict against the actual stationary captive until projection
            // recovers. 47 must be able to step away without overtaking him.
            if(nextReach>std::max(.70f*scale,currentReach)+.001f*scale||
               nextReach+.0001f*scale<std::min(.36f*scale,currentReach)||
               HorizontalDot(currentOffset,nextOffset)<=0)return false;
        }
        PairGoal goal{};
        return FindPairGoal({hero,forward,true},{nextHero,rotated,true},start,captiveForward,floor,goal,
            !pairLookTurn,lease.gripMotion.initialized);
    };
    if(clear(requested))return requested;
    const bool moving=requested.Moving();
    const bool turning=requested.turn!=0;
    const PairStep walk{requested.translation,0};
    if(moving&&turning&&clear(walk))return walk;
    // Preserve the clear component of a diagonal that clips a doorway.
    // Both candidate axes still sweep the entire captive.
    const auto along=forward*HorizontalDot(requested.translation,forward);
    PairStep axes[]{{along,0},{requested.translation-along,0}};
    if(axes[0].Moving()&&axes[1].Moving()){
        if(L::Length(axes[0].translation)<L::Length(axes[1].translation))std::swap(axes[0],axes[1]);
        for(const auto step:axes)if(clear(step))return step;
    }
    const PairStep rotate{{},requested.turn};
    if(moving&&turning&&clear(rotate))return rotate;
    // A shorter step can still approach a wall or ledge during a long frame.
    const PairStep shortStep{requested.translation*.5f,requested.turn*.5f};
    return clear(shortStep)?shortStep:PairStep{};
}
// Correct the final WASD-derived motion. Wrist adjustments to the captive
// are collision-checked later, independently of the captor's movement.
void __fastcall ShieldDirection(void* object,void*,const float* basis,const float* position,float* movement,float* rotation){
    originalShieldDirection(object,basis,position,movement,rotation);
    const auto controller=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t owner=0;
    if(!enabled||!nativeMode||thread!=GetCurrentThreadId()||
       !Slot(controller,0x6C,0x220810)||!Slot(controller,0x48,0x228050)||
       !ReadMemory(controller+0x38,owner)||owner!=player||!LinkedPair())return;
    const float nativeSpeed=std::hypot(movement[0],movement[2]);
    movement[0]=movement[2]=rotation[1]=0;
    pairLookTurn=false;
    visualIdle=true;
    pairStepClip=-1;pairVisualGait=0;
    WriteMemory(controller+0x58,controller+0x4D4); // Paused and blocked motions use the native idle descriptor.
    const auto tick=GetTickCount();
    if(!pairInputValid||tick-movementTick>100||!Scene()||!Same(lease.actor,true))return;
    // Native positive yaw rotates the actor's forward toward its right.
    const float turnAxis=std::clamp(requestedTurn,-1.f,1.f);
    const float stickTurn=std::isfinite(turnAxis)&&std::fabs(turnAxis)>HostageWalk::TurnDeadzone?
        std::copysign((std::fabs(turnAxis)-HostageWalk::TurnDeadzone)/(1-HostageWalk::TurnDeadzone),turnAxis)*
            HostageWalk::FullStickTurnPerFrame:0.f;
    L::V translation{};
    float actorBasis[9]{},actorRoot[3]{};
    L::V forward{};
    if(!ReadRoot(player,actorBasis,actorRoot)||!PairForward(actorBasis,forward))return;
    float turn=stickTurn;
    const auto gaze=L::Flat(requestedLook);
    if(turn==0&&L::Length(gaze)>.35f){
        const float error=BodyHeading::Wrap(PairYaw(gaze)-PairYaw(forward));
        followingLook=std::fabs(error)>(followingLook?.045f:.10f);
        if(followingLook){turn=std::clamp(error*.095f,-.04f,.04f);pairLookTurn=true;}
    }else followingLook=false;
    const float length=std::hypot(requestedMovement.x,requestedMovement.z);
    if(movementValid&&std::isfinite(length)&&length>=HostageWalk::MoveDeadzone){
        const float side=requestedMovement.x,along=requestedMovement.z;
        const int gait=std::fabs(along)>=std::fabs(side)?(along>=0?0:1):(side>=0?2:3);
        const float walkRate=PairedWalkRate(controller,gait,nativeSpeed);
        const float directionScale=walkRate*std::min(length,1.f)/length;
        if(std::isfinite(directionScale)&&directionScale>0){
            translation={
                -(actorBasis[6]*requestedMovement.x+actorBasis[0]*requestedMovement.z)*directionScale,0,
                -(actorBasis[8]*requestedMovement.x+actorBasis[2]*requestedMovement.z)*directionScale
            };
        }
    }
    const PairStep requested{translation,turn};
    if(!requested.Moving()&&turn==0)return;
    const auto hero=Vector(actorRoot);
    const auto step=FitPairStep(controller,hero,forward,requested);
    if(!step.Moving()&&step.turn==0){++current.blockedMoves;return;}
    lease.entry={}; // Accepted stick locomotion takes over from the entry roots.
    std::uintptr_t descriptor=0;
    if(step.Moving()){
        // Both actors use the gait for the accepted motion, including a
        // clear sideways component instead of walking into an obstacle.
        const L::V right{-actorBasis[6],0,-actorBasis[8]};
        pairStepClip=lease.walk.Update(HorizontalDot(step.translation,forward),HorizontalDot(step.translation,right),tick);
        if(pairStepClip>=0)descriptor=controller+PairGaitOffsets[pairStepClip];
        lease.walkedAt=tick;
    }else if(!pairLookTurn){
        // These are the native negative/positive yaw descriptors in 620810.
        descriptor=controller+(step.turn<0?0x274:0x294);
    }
    std::uintptr_t clip=0;
    if(descriptor&&ReadMemory(descriptor+0x18,clip)&&clip){
        WriteMemory(controller+0x58,descriptor);
        pairVisualGait=step.Moving()?static_cast<unsigned>(pairStepClip+1):(step.turn<0?5u:6u);
    }
    movement[0]=step.translation.x;
    movement[2]=step.translation.z;
    rotation[1]=step.turn;
    visualIdle=!step.Moving()&&pairLookTurn;
    if(logFile&&tick-movementLogTick>=500){
        movementLogTick=tick;
        RuntimePaths::Print(logFile,"tick=%u event=native-paired-movement vector=(%.3f,%.3f) turn=%.4f\n",
            tick,movement[0],movement[2],rotation[1]);
    }
}
// WeaponControl starts the controller's Reload_Down substate before it
// reaches the reload virtual. Do not consume that transition for a VR lease.
void __fastcall ShieldReloadDown(void* object,void*){
    const auto controller=reinterpret_cast<std::uintptr_t>(object);
    std::uintptr_t owner=0,shield=0;
    if(nativeMode&&thread==GetCurrentThreadId()&&LinkedPair()&&
       ReadMemory(player+0x5F4,shield)&&shield==controller&&
       ReadMemory(controller+0x38,owner)&&owner==player){
        if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%lu event=blocked-shield-reload-down ref=%u\n",GetTickCount(),lease.actor.ref);
        return;
    }
    originalShieldReloadDown(object);
}
bool IncapacitatedVictim(const L::Actor& actor){
    unsigned char state=1;float health=0;
    return actor.ref&&actor.scene==scene&&resolve(actor.ref)==actor.object&&Slot(actor.object,0x120,0xE7770)&&
        ReadMemory(actor.object+0x5E2,state)&&ReadMemory(actor.object+0x928,health)&&std::isfinite(health)&&
        (state<=3&&(state!=1||health<=0));
}
bool TicketValid(){std::uintptr_t model=0;
    return releaseTicket.hero==player&&Scene()&&releaseTicket.actor.scene==scene&&
        resolve(releaseTicket.actor.ref)==releaseTicket.actor.object&&Actor(releaseTicket.actor.object,false)&&
        ReadMemory(releaseTicket.actor.object+0x6C,model)&&model==releaseTicket.actor.model;}
void NotifyReleased(const L::Actor& a){
    if(!Scene()||resolve(a.ref)!=a.object||!Actor(a.object,true))return;
    float basis[9]{},position[3]{};
    if(ReadActorWorldRoot(player,[](std::uintptr_t at,auto& out){return ReadMemory(at,out);},basis,position)){
        ThrowWitnessLogic::Perception event{};
        event.subject=reference(reinterpret_cast<void*>(player));
        std::memcpy(event.position,position,sizeof(position));
        L::Actor victim{};if(Describe(a.ref,victim))event.distance=L::Length(Vector(position)-victim.root*scale);
        std::uintptr_t sys=0;unsigned tick=0;
        if(ReadMemory(GameAddress::At(executable,0x420820),sys)&&sys&&ReadMemory(sys+0x48,tick))event.seconds=tick*.001f;
        std::uintptr_t outfit=0,table=0;
        if(ReadMemory(player+0xFD0,outfit)&&outfit&&ReadMemory(outfit,table)&&table){
            const auto ref=reference(reinterpret_cast<void*>(outfit));if(resolve(ref)==outfit)event.disguise=ref;
        }
        if(event.subject){originalMessage(reinterpret_cast<void*>(a.object),0x91F,&event,nullptr);++current.releaseReactions;}
    }
}
using StopAnimsFn=void(__thiscall*)(void*,bool);
SpeedFn moveMultiplier=nullptr;StopAnimsFn stopAnims=nullptr;
std::uintptr_t regrabObject=0;std::uint32_t regrabTick=0;
using FindAnimFn=std::uintptr_t(__thiscall*)(void*,const char*);
using BlendPoseFn=void(__thiscall*)(void*,void*,float,float,bool,unsigned);
FindAnimFn findAnim=nullptr;BlendPoseFn blendPose=nullptr;
using SampleClipFn=NativeAnimationSample::Decode;
using InitSampleFn=NativeAnimationSample::Init;
using FitSampleFn=NativeAnimationSample::Fit;
SampleClipFn sampleClip=nullptr;InitSampleFn initSample=nullptr;FitSampleFn fitSample=nullptr;
bool SampleCaptive(std::uintptr_t clip,float frame,std::uintptr_t resource,CaptiveAnimation::Pose& pose){
    return NativeAnimationSample::Pose(lease.actor.model,clip,frame,resource,initSample,sampleClip,fitSample,
        [](std::uintptr_t at,auto& value){return ReadMemory(at,value);},pose);
}
void CaptureUpperAnimation(){
    if(lease.upper.start||(lease.upperTick&&now-lease.upperTick<1000)||!lease.confirmed||!Same(lease.actor,true)||!findAnim)return;
    lease.upperTick=now;
    std::uintptr_t pool=0,first=0,sys=0,manager=0,resource=0,raw=0;unsigned entries=0;
    if(!ReadMemory(GameAddress::At(executable,0x5AC998),pool)||!pool||!ReadMemory(pool,first)||!ReadMemory(pool+4,entries)||entries>65536||
       !ReadMemory(GameAddress::At(executable,0x420820),sys)||!ReadMemory(sys+GameLayout::SystemEngineOffset(),manager)||!manager||
       !ReadMemory(manager+0x18,resource)||!resource||!ReadMemory(resource+0x10,raw)||!raw)return;
    constexpr const char* names[]{"/AI/Surrender","/AI/Surrender_Crouch","/Human_Shield/Ambient","/Human_Shield/Reload_Down"};
    const auto loadedClip=[&](const char* name,short& frames)->std::uintptr_t{
        const auto clip=findAnim(reinterpret_cast<void*>(lease.actor.object),name);
        unsigned loaded=0;
        if(!clip||clip<first||(clip-first)%64||(clip-first)/64>=entries||
           !ReadMemory(clip+4,frames)||frames<=1||frames>=10000||!ReadMemory(clip+8,loaded)||!(loaded&4u))return 0;
        return clip;
    };
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);++i){
        short frames=0;
        const auto clip=loadedClip(names[i],frames);
        if(!clip)continue;
        auto& upper=lease.upper;
        const float end=float(frames-1)-.001f;
        if(!upper.keys[0].count&&!SampleCaptive(clip,0,resource,upper.keys[0]))continue;
        if(!SampleCaptive(clip,end*.24f,resource,upper.keys[1])||
           !SampleCaptive(clip,end*.46f,resource,upper.keys[2])||
           !SampleCaptive(clip,end,resource,upper.keys[3]))continue;
        const char* alternateName=names[i];
        upper.alternate=upper.keys[2];
        // Pair a raised pose with a lower pose, using the shield's own
        // reload-down clip on actors without a second surrender animation.
        constexpr unsigned order[4][3]{{1,3,2},{0,2,3},{1,3,0},{0,2,1}};
        for(const auto choice:order[i]){
            short otherFrames=0;
            const auto other=loadedClip(names[choice],otherFrames);
            if(!other||other==clip)continue;
            if(SampleCaptive(other,float(otherFrames-1)-.001f,resource,upper.alternate)&&
               upper.alternate.count==upper.keys[3].count){
                alternateName=names[choice];break;
            }
            upper.alternate=upper.keys[2];
        }
        upper.firstRestMs=950+(lease.actor.ref%5)*90;
        upper.restMs=3300+(lease.actor.ref%17)*100;
        upper.start=now;
        if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%u event=native-surrender-sampled ref=%u bones=%u clip=%s frames=%d raiseMs=%u alternate=%s\n",
            now,lease.actor.ref,upper.keys[3].count,names[i],frames,CaptiveAnimation::Raise::DurationMs,alternateName);
        return;
    }
}
void SpeakOnGrab(){
    auto& voice=lease.voice;
    if(voice.done||!voiceSlot||!isSpeaking||!playSpeech||!lease.confirmed||!LinkedPair())return;
    std::uintptr_t manager=0,action=0,movement=0,shield=0;
    unsigned id=0,stance=0;
    if(!ReadMemory(player+0x17C,manager)||!manager||!ReadMemory(manager+4,action)||
       (action&&(!ReadMemory(action+4,id)||id))||
       !ReadMemory(player+0xB64,stance)||!(stance&0x2000u)||
       !ReadMemory(player+0x654,movement)||!movement||!ReadMemory(player+0x5F4,shield)||movement!=shield)return;
    const auto actor=lease.actor.object;
    auto* speaker=reinterpret_cast<void*>(actor);
    if(!voice.opened)voice.opened=now;
    unsigned currentHandle=0;
    if(!ReadMemory(actor+0x208,currentHandle))return;
    const bool playing=currentHandle&&isSpeaking(speaker);
    if(voice.handle){
        if(currentHandle==voice.handle&&playing){
            if(now-voice.started<180)return;
            voice.done=true;
            if(auto& log=EventLog())RuntimePaths::Print(log,
                "tick=%u event=native-grab-speech ref=%u age=%u confirmedMs=%u attempts=%u source=%s\n",
                now,lease.actor.ref,voice.started-lease.entryTick,now-voice.started,voice.attempts,
                voice.nativeLine?"game":"fallback");
            return;
        }
        if(now-voice.started<75)return;
        voice.handle=0;
    }
    // A successful native entry can supply its own line. Track only a sound
    // acquired after contact so ambient speech cannot satisfy this check.
    if(playing&&currentHandle!=voice.initialHandle){
        voice.handle=currentHandle;
        voice.nativeLine=true;
        voice.started=now;
        return;
    }
    if(voice.attempts>=2||now-voice.opened>1350){
        voice.done=true;
        if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%u event=native-grab-speech-unavailable ref=%u attempts=%u\n",
            now,lease.actor.ref,voice.attempts);
        return;
    }
    if(voice.poll&&now-voice.poll<90)return;
    voice.poll=now;
    std::uintptr_t dialog=0,system=0,audio=0;
    unsigned bank=0;
    unsigned char flags=0;
    if(!Slot(actor,0x660,0x237440)||!ReadMemory(actor+0x20C,bank)||!bank||
       !ReadMemory(data+0x69A8,dialog)||!dialog||!ReadMemory(dialog+0x54,flags)||
       !ReadMemory(GameAddress::At(executable,0x420820),system)||!system||
       !ReadMemory(system+0xB0C,audio)||!audio){
        voice.done=true;return;
    }
    // Native voice-bank slot for the localized line spoken by the captive.
    const unsigned line=voiceSlot(reinterpret_cast<void*>(actor+0x20C),45);
    if(!line){voice.done=true;return;}
    if((flags&1)||playing)return;
    const unsigned handle=playSpeech(speaker,line,0);
    if(handle){voice.handle=handle;voice.nativeLine=false;voice.started=now;++voice.attempts;}
}
unsigned releaseDelay=6000,releaseDelayMax=10000;std::uint32_t releaseRandom=0;float releaseDistance=1.8f;bool releasePose=true;
struct Waiting {L::Actor actor{};std::uintptr_t hero=0,boid=0,animation=0,releaseAction=0;
    float movement=1,health=0,frame=0,basis[9]{},position[3]{};L::V navigation{};std::uintptr_t group=0,parent=0;
    std::uint32_t hitAt=0;bool path=false,preparing=false,crouched=false;unsigned standFrames=0;L::ReleaseGrace timer{};} waiting;
void AcquisitionPose(L::Actor& actor,L::V hand){
    ReadContactPose(actor);
    if(!waiting.crouched||waiting.actor.object!=actor.object||waiting.actor.ref!=actor.ref||
       waiting.actor.model!=actor.model||waiting.actor.scene!=actor.scene)return;
    // The game first blends the waiting actor to standing. Preserve the
    // original lower contact through that blend so a continuous grip can
    // finish the native entry even if the player does not raise their hand.
    auto low=actor;
    low.head.y=std::min(low.head.y,low.root.y+1.05f);
    low.chest.y=low.head.y-.28f;
    if(L::ContactDistance(low,hand)<L::ContactDistance(actor,hand))actor=low;
}
bool WaitingValid(){std::uintptr_t model=0,boid=0;
    return waiting.hero==player&&Scene()&&waiting.actor.scene==scene&&
        resolve(waiting.actor.ref)==waiting.actor.object&&Actor(waiting.actor.object,false)&&
        ReadMemory(waiting.actor.object+0x6C,model)&&model==waiting.actor.model&&
        ReadMemory(waiting.actor.object+0x3F4,boid)&&boid==waiting.boid;
}
bool WaitingHealthy(){
    float health=0;
    if(!Actor(waiting.actor.object,true)||!ReadMemory(waiting.actor.object+0x928,health))return false;
    if(health<waiting.health){
        waiting.hitAt=now;
        if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%u event=release-wait-hit ref=%u hp=%.2f\n",now,waiting.actor.ref,health);
    }
    waiting.health=health;
    return true;
}
void EndWaiting(bool notify,bool stopPose=true){
    const auto old=waiting;const bool valid=WaitingValid();waiting={};
    if(!valid)return;
    unsigned char pf=0;
    if(ReadMemory(old.actor.object+0x8D8,pf)&&!(pf&0x80))pathEnabled(reinterpret_cast<void*>(old.actor.object),old.path||notify);
    if(auto& log=EventLog()){RuntimePaths::Print(log,"tick=%u event=release-wait-end ref=%u notify=%u\n",now,old.actor.ref,notify);}
    float movement=0;if(moveMultiplier&&ReadMemory(old.actor.object+0x5B0,movement)&&movement==0)
        moveMultiplier(reinterpret_cast<void*>(old.actor.object),old.movement);
    if(stopPose&&stopAnims&&old.animation)stopAnims(reinterpret_cast<void*>(old.actor.object),false);
    if(notify)NotifyReleased(old.actor);
}
void RestoreWaitingPosition(void* object){
    setActorPose(object,waiting.basis,waiting.position);
    L::V point{};
    if(BoidPosition(waiting.boid,point)&&L::Length(point-waiting.navigation)>.01f){
        float goal[3]{};Store(waiting.navigation*scale,goal);
        teleportBoid(reinterpret_cast<void*>(waiting.boid),goal);
    }
}
void ApplyWaitingPose(void* object){
    // Keep the placement lease through glancing hits, but give the native
    // impact pose a short window before resuming the kneel.
    if(waiting.animation&&blendPose&&(!waiting.hitAt||now-waiting.hitAt>=300))
        blendPose(object,reinterpret_cast<void*>(waiting.animation),waiting.frame,1.f,true,0);
}
void StartWaiting(const L::Actor& a,const ReleaseAnchor& anchor={},std::uintptr_t releaseAction=0){
    EndWaiting(true);
    std::uintptr_t boid=0;unsigned char pf=0;
    if(!releaseDelay||!Scene()||!Actor(a.object,true)||!ReadMemory(a.object+0x3F4,boid)||!boid||
       !ReadMemory(a.object+0x8D8,pf)){
        NotifyReleased(a);return;
    }
    waiting.actor=a;waiting.hero=player;waiting.boid=boid;waiting.path=(pf&0x80)!=0;waiting.releaseAction=releaseAction;
    if(!moveMultiplier||!ReadMemory(a.object+0x5B0,waiting.movement)||!std::isfinite(waiting.movement)||waiting.movement<0||waiting.movement>100||
       !WaitingValid()||!ReadMemory(a.object+0x928,waiting.health)||!std::isfinite(waiting.health)||waiting.health<=0||
       !GroupFor(a.object,waiting.parent,waiting.group)||!BoidPosition(boid,waiting.navigation)){
        waiting={};NotifyReleased(a);return;
    }
    const bool restorePlacement=anchor.boid==boid;
    if(restorePlacement){
        std::memcpy(waiting.basis,anchor.basis,sizeof(waiting.basis));
        std::memcpy(waiting.position,anchor.position,sizeof(waiting.position));
        waiting.navigation=anchor.navigation;
    }else if(!ReadRoot(waiting.group,waiting.basis,waiting.position)){
        waiting={};NotifyReleased(a);return;
    }
    // This is the actual actor movement multiplier. +3F4/+34 is avoidance
    // weight, not speed; clearing it never prevented root-motion movement.
    if(!releaseRandom)releaseRandom=now^static_cast<std::uint32_t>(player)^a.ref;
    const auto duration=L::ReleaseDelay(releaseDelay,releaseDelayMax,releaseRandom);
    // A short step back to reload cannot consume the guaranteed part of the
    // wait. Distance only shortens the randomized extra time.
    waiting.actor.root=Vector(waiting.position)*(1/scale);
    waiting.timer.Start(now,duration,releaseDistance,releaseDelay);
    if(releasePose&&findAnim&&blendPose&&Slot(a.object,0x204,0x116080)){
        struct ReleasePose {const char* name;bool crouched;};
        constexpr ReleasePose poses[]{{"/AI/Surrender_Crouch",true},{"/Human_Shield/Reload_Down",true},{"/AI/Surrender",false}};
        for(const auto& pose:poses){
            const auto header=findAnim(reinterpret_cast<void*>(a.object),pose.name);short frames=0;
            if(header&&ReadMemory(header+4,frames)&&frames>1&&frames<10000){
                // Match the held endpoint of the stock reload-down pose and
                // stay inside the clip at the final sample boundary.
                waiting.animation=header;waiting.frame=static_cast<float>(frames-1)*0.99987793f;
                waiting.crouched=pose.crouched;break;
            }
        }
    }
    auto* object=reinterpret_cast<void*>(a.object);
    pathEnabled(object,false);moveMultiplier(object,0);
    if(restorePlacement)RestoreWaitingPosition(object);
    ApplyWaitingPose(object);
    if(auto& log=EventLog()){RuntimePaths::Print(log,"tick=%u event=release-wait ref=%u duration=%u distance=%.2f pose=%u crouched=%u\n",
        now,a.ref,duration,releaseDistance,waiting.animation?1u:0u,waiting.crouched?1u:0u);}
}
void UpdateWaiting(bool paused){
    if(!waiting.actor.ref)return;
    // Scene() intentionally rejects paused worlds; defer both mutation and time.
    std::uintptr_t sys=0,manager=0;unsigned char nativePaused=0;
    if(ReadMemory(GameAddress::At(executable,0x420820),sys)&&sys&&ReadMemory(sys+GameLayout::SystemEngineOffset(),manager)&&manager)
        ReadMemory(manager+0xBC,nativePaused);
    if(paused||nativePaused){waiting.timer.tick=now;return;}
    if(!WaitingValid()){waiting={};return;}
    if(!WaitingHealthy()){EndWaiting(false,false);return;}
    std::uintptr_t nativeVictim=0;
    if(ReadMemory(player+0x1050,nativeVictim)&&nativeVictim==waiting.actor.object){EndWaiting(false,false);return;}
    // A paused inventory may stop player callbacks entirely. Do not charge
    // that silent interval to the first resumed tick's six-second budget.
    if(now-waiting.timer.tick>500)waiting.timer.tick=now;
    float basis[9]{},hero[3]{};
    if(!ReadActorWorldRoot(player,[](std::uintptr_t at,auto& out){return ReadMemory(at,out);},basis,hero)||
       !waiting.timer.Update(now,Vector(hero)*(1/scale),waiting.actor.root,false))EndWaiting(true);
}
bool FinishEntryClip(std::uintptr_t actor,std::uintptr_t clip){
    std::uintptr_t model=0;short frames=0;unsigned char count=0;
    if(!clip||!ReadMemory(clip+4,frames)||frames<2||frames>10000||!ReadMemory(actor+0x6C,model)||!model||
       !ReadMemory(model+0xD8,count)||count>4)return false;
    bool done=false;
    for(unsigned i=0;i<count;++i){unsigned char slot=0;std::uintptr_t current=0;unsigned flags=0;
        if(!ReadMemory(model+0xD4+i,slot)||slot>=4)continue;const auto at=model+slot*0x2C;
        if(ReadMemory(at+0x24,current)&&current==clip&&ReadMemory(at+0x3C,flags)&&(flags&7u)){
            // Cross the original end marker on the NEXT animation update so
            // its real callback/queue completion still executes exactly once.
            done=WriteMemory(at+0x28,float(frames-1)-.01f)||done;
        }
    }return done;
}
std::uintptr_t PlayEntryAnimation(void* object,std::uintptr_t clip,unsigned flags,float start,float end,float speed,std::uintptr_t caller){
    // The hero reaches PlayAnim directly. The captive reaches it through
    // ZHM3Actor's wrapper, after the exact grab call resolved its entry clip.
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    bool* started=nullptr;
    if(thread==GetCurrentThreadId()&&fastEntry.action&&clip&&flags==1&&start==0&&speed==1){
        if(actor==player&&clip==fastEntry.heroClip&&caller==GameAddress::At(executable,0x210E3E))started=&fastEntry.heroStarted;
        if(actor==lease.actor.object&&clip==fastEntry.captiveClip&&caller==GameAddress::At(executable,0x102AFF))started=&fastEntry.captiveStarted;
    }
    short frames=0;
    if(!started||!ReadMemory(clip+4,frames)||frames<2||frames>10000||end!=float(frames-1))
        return originalPlayAnimation(object,clip,flags,start,end,speed);

    // PlayAnim initializes both playheads and samples the start frame before
    // returning. Set its no-blend flag and leave one native end-marker crossing.
    const float lastFrame=end-.01f;
    const auto track=originalPlayAnimation(object,clip,flags|2u,lastFrame,end,speed);
    *started=track!=0;
    if(track&&logFile)RuntimePaths::Print(logFile,"tick=%lu event=hostage-entry-skip actor=%s clip=%p start=%.2f end=%.2f\n",
        GetTickCount(),actor==player?"hero":"captive",reinterpret_cast<void*>(clip),lastFrame,end);
    return track;
}
std::uintptr_t __fastcall EntryAnimation(void* object,void*,std::uintptr_t clip,unsigned flags,float start,float end,float speed){
    return PlayEntryAnimation(object,clip,flags,start,end,speed,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));
}
void __fastcall PairAlign(void* action,void*){
    if(instantGrip&&thread==GetCurrentThreadId()&&fastEntry.action==reinterpret_cast<std::uintptr_t>(action)&&lease.signalled&&Same(lease.actor,true))return;
    originalPairAlign(action);
}
bool __fastcall GrabExecute(void* object,void*){
    const auto action=reinterpret_cast<std::uintptr_t>(object);std::uintptr_t clip=0;
    const bool owned=instantGrip&&nativeMode&&enabled&&thread==GetCurrentThreadId()&&lease.signalled&&
        EntryAction(action)&&ReadMemory(action+0x0C,clip)&&clip&&Scene()&&Same(lease.actor,true);
    if(!owned)return originalGrabExecute(object);
    SaveEntryRoots(action);
    const auto previous=fastEntry;
    fastEntry={action,clip};
    const auto result=originalGrabExecute(object);
    const auto started=fastEntry;
    fastEntry=previous;
    StabilizeEntry();
    if(!started.heroStarted)FinishEntryClip(player,clip);
    unsigned short id=0;if(!started.captiveStarted&&originalClipById&&ReadMemory(GameAddress::At(executable,0x402CF4),id))
        FinishEntryClip(lease.actor.object,originalClipById(reinterpret_cast<void*>(lease.actor.object),id));
    if(logFile){RuntimePaths::Print(logFile,"tick=%u event=instant-grip-entry ref=%u\n",now,lease.actor.ref);}
    return result;
}
// 92D is not a neutral completion: the held-NPC script applies accumulated
// choke damage before returning to ordinary AI. Mark the notification consumed
// BEFORE native cleanup, including the later queue-owned Terminate call.
bool ReleaseMatches(std::uintptr_t action,const L::Actor& actor,std::uintptr_t hero){
    std::uintptr_t owner=0,victim=0;unsigned id=0;
    return Slot(action,8,0x210F20)&&ReadMemory(action+4,id)&&id==NativeHostageAction::Release&&
        ReadMemory(action+0x0C,owner)&&owner==hero&&
        ReadMemory(action+0x10,victim)&&victim==actor.object;
}
void __fastcall ReleaseTerminate(void* object,void*){
    const auto action=reinterpret_cast<std::uintptr_t>(object);
    bool restorePlacement=false;
    if(nativeMode&&thread==GetCurrentThreadId()){
        if(lease.signalled&&lease.player==player&&Same(lease.actor,false)&&
           ReleaseMatches(action,lease.actor,player)){
            // Weapon selection can request native release while grip is still
            // held. Cancel that action without detaching the live paired hold.
            WriteMemory(action+0x14,static_cast<unsigned char>(1));return;
        }
        const bool fatal=releaseTicket.hero==player&&Scene()&&(releaseTicket.fatal||IncapacitatedVictim(releaseTicket.actor));
        if((fatal||TicketValid())&&ReleaseMatches(action,releaseTicket.actor,player)){
            std::uintptr_t victim=0;
            if(!ReadMemory(player+0x1050,victim)||(victim&&victim!=releaseTicket.actor.object)||
               (fatal&&(releaseTicket.cleanupDone||!IncapacitatedVictim(releaseTicket.actor))))return;
            WriteMemory(action+0x14,static_cast<unsigned char>(1));
            if(fatal){releaseTicket.fatal=true;releaseTicket.cleanupDone=true;}
        }
        restorePlacement=waiting.releaseAction==action&&WaitingValid()&&ReleaseMatches(action,waiting.actor,player);
    }
    releaseCleanup(object);
    // The queue can perform native cleanup again after Execute returns.
    if(restorePlacement&&WaitingValid()&&WaitingHealthy()){
        waiting.releaseAction=0;
        auto* captive=reinterpret_cast<void*>(waiting.actor.object);
        RestoreWaitingPosition(captive);
        ApplyWaitingPose(captive);
    }
}
bool __fastcall ReleaseExecute(void* object,void*){
    if(thread!=GetCurrentThreadId())return originalReleaseExecute(object);
    const auto action=reinterpret_cast<std::uintptr_t>(object);
    if(nativeMode&&lease.signalled&&lease.player==player&&Scene()&&(Same(lease.actor,false)||IncapacitatedVictim(lease.actor))&&
       ReleaseMatches(action,lease.actor,player)){
        WriteMemory(action+0x14,static_cast<unsigned char>(1));return false;
    }
    if(nativeMode&&releaseTicket.hero==player&&ReleaseMatches(action,releaseTicket.actor,player)&&Scene()&&
       (releaseTicket.fatal||TicketValid()||IncapacitatedVictim(releaseTicket.actor))){
        std::uintptr_t victim=0;
        if(!ReadMemory(player+0x1050,victim)||(victim&&victim!=releaseTicket.actor.object))return false;
        const bool fatal=releaseTicket.fatal||IncapacitatedVictim(releaseTicket.actor);
        if(fatal&&(releaseTicket.cleanupDone||!IncapacitatedVictim(releaseTicket.actor)))return false;
        WriteMemory(action+0x14,static_cast<unsigned char>(1));
        const auto ticket=releaseTicket;
        if(fatal){releaseTicket.fatal=true;releaseTicket.cleanupDone=true;}
        releaseCleanup(object);
        if(!fatal){StartWaiting(ticket.actor,ticket.anchor,action);++current.peacefulReleases;releaseTicket={};}
        return false;
    }
    return originalReleaseExecute(object);
}
// The native shield movement normally releases the forced camera when its
// controller loses ownership. A fatal hit can arrive before that controller
// ever takes over, or after the release action has left the queue.
bool RecoverReleasedCamera(const ReleaseTicket& ticket){
    if(!ticket.camera||!leaveForcedCamera)return true;
    const auto camera=PlayerCamera();
    if(camera!=ticket.camera)return true;
    if(!ReadyCamera(camera))return false;
    std::uintptr_t movement=0,primary=0,shield=0,strategy=0,expected=0;
    int mode=0,stack[4]{};
    unsigned char forced=0,toggle=0;
    if(!ReadMemory(player+0x654,movement)||!ReadMemory(player+0x5DC,primary)||!ReadMemory(player+0x5F4,shield)||
       !ReadMemory(camera+0xD0,mode)||!ReadMemory(camera+0xD4,stack)||!ReadMemory(player+0xFF5,forced)||
       !ReadMemory(player+0x104D,toggle))return false;
    if(movement&&movement==shield)return false; // Native RemoveControl still owns its camera/FOV exit.
    if((movement&&movement!=primary)||mode<1||mode>2||forced>1||stack[1]||stack[2]||stack[3])return true;
    if(!ReadMemory(camera+0x98,strategy)||!strategy||!ReadMemory(camera+(mode==1?0xA4:0xA0),expected)||strategy!=expected)return true;
    if(!stack[0]){
        if(forced&&!HostageRecovery::ClearForced(executable,player,[](auto at,auto& value){return ReadMemory(at,value);},
            [](auto at,const auto& value){return WriteMemory(at,value);}))return false;
        if(toggle)return true;
    }else if(mode!=1||stack[0]!=2||forced!=1)return true;
    leaveForcedCamera(reinterpret_cast<void*>(player));
    if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%u event=native-pair-camera-release ref=%u\n",now,ticket.actor.ref);
    return true;
}
void ServiceIncapacitatedRelease(std::uintptr_t victim,std::uintptr_t active,unsigned actionId){
    const auto ticket=releaseTicket;
    unsigned char cinematic=1;
    if(!ReadMemory(player+0x88,cinematic)||cinematic)return;
    if(actionId){
        if(now-ticket.requested>500&&victim&&ReleaseMatches(active,ticket.actor,player))
            ReleaseExecute(reinterpret_cast<void*>(active),nullptr);
        return;
    }
    if(victim&&!IncapacitatedVictim(ticket.actor))return;
    unsigned flags=0;
    if(!ReadMemory(player+0xB64,flags)||(victim&&!setShieldTarget))return;
    if((flags&0x2000u)&&!WriteMemory(player+0xB64,flags&~0x2000u))return;
    if(victim){
        setShieldTarget(reinterpret_cast<void*>(player),nullptr);
        if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%u event=native-incapacitated-detach ref=%u\n",now,ticket.actor.ref);
    }
    if(RecoverReleasedCamera(ticket))releaseTicket={};
}
void ServiceRelease(){
    if(!releaseTicket.hero||!Scene())return;
    if(releaseTicket.hero!=player||releaseTicket.actor.scene!=scene){releaseTicket={};return;}
    std::uintptr_t victim=0;if(!ReadMemory(player+0x1050,victim))return;
    if(victim&&victim!=releaseTicket.actor.object){releaseTicket={};return;}
    if(releaseTicket.fatal||IncapacitatedVictim(releaseTicket.actor)){
        releaseTicket.fatal=true;
        std::uintptr_t manager=0,active=0;unsigned id=0;
        if(ReadMemory(player+0x17C,manager)&&manager&&ReadMemory(manager+4,active)&&(!active||ReadMemory(active+4,id)))
            ServiceIncapacitatedRelease(victim,active,id);
        return;
    }
    if(!TicketValid()){releaseTicket={};return;}
    if(!victim){
        if(!NativeOwned()&&releaseTicket.linked&&Actor(releaseTicket.actor.object,true)){
            const auto ticket=releaseTicket;releaseTicket={};
            StartWaiting(ticket.actor,ticket.anchor);
            ++current.peacefulReleases;
            if(auto& log=EventLog())RuntimePaths::Print(log,"tick=%u event=release-already-unlinked ref=%u\n",now,ticket.actor.ref);
        }else if(!NativeOwned()&&now-releaseTicket.requested>2000)releaseTicket={};
        return;
    }
    if(releaseTicket.action){
        std::uintptr_t manager=0,active=0;
        if(now-releaseTicket.requested>1500&&ReadMemory(player+0x17C,manager)&&manager&&ReadMemory(manager+4,active)&&
           active==releaseTicket.action&&ReleaseMatches(active,releaseTicket.actor,player)){
            if(logFile){RuntimePaths::Print(logFile,"tick=%u event=native-release-watchdog ref=%u\n",now,releaseTicket.actor.ref);}
            ReleaseExecute(reinterpret_cast<void*>(active),nullptr);
        }
        return;
    }
    std::uintptr_t manager=0,enter=0,table=0;unsigned id=0;
    if(!ReadMemory(player+0x17C,manager)||!manager||!ReadMemory(manager+4,enter))return;
    if(enter&&ReadMemory(enter,table)&&table==GameAddress::At(executable,0x3923E0)&&
       ReadMemory(enter+4,id)&&id==NativeHostageAction::Grab)return;
    // A tap can release while Grab.Execute is still playing. The entry callback
    // sets the held flags later; completing Release before it leaves a native
    // shield/camera lock with no captive. Wait for the queue to finish entry.
    const auto action=createAction(reinterpret_cast<void*>(player),NativeHostageAction::Release);
    std::uintptr_t actualOwner=0,actualVictim=0;
    if(!action||!Slot(action,8,0x210F20)||!ReadMemory(action+0x0C,actualOwner)||actualOwner!=player||
       !ReadMemory(action+0x10,actualVictim)||actualVictim!=victim)return;
    releaseTicket.action=action;
    queueAction(reinterpret_cast<void*>(player),reinterpret_cast<void*>(action));
}
std::uintptr_t PairedProjectileDirection(void* victim,void* packet){
    if(!packet||victim==reinterpret_cast<void*>(player)||victim==reinterpret_cast<void*>(lease.actor.object)||
       !enabled||!nativeMode||thread!=GetCurrentThreadId()||!LinkedPair())return 0;
    const auto address=reinterpret_cast<std::uintptr_t>(packet);
    std::uintptr_t coli=0;
    unsigned weapon=0,source=0,left=0,right=0;
    if(!ReadMemory(address,coli)||!coli||!ReadMemory(address+8,weapon)||!weapon||
       !ReadMemory(address+0xC,source)||!source||resolve(source)!=player||
       !ReadMemory(player+0x328,left)||!ReadMemory(player+0x3A8,right)||(weapon!=left&&weapon!=right))return 0;
    float delta[3]{};
    if(!ReadMemory(coli+offsetof(Coli,delta),delta)||!HostageBackGrip::Finite(delta,3)||
       L::Length(Vector(delta))<.001f)return 0;
    return coli+offsetof(Coli,delta);
}
void ProjectileDirection(float* vector,std::uintptr_t caller){
    if(caller==projectileNegateReturn&&pairedProjectileDirection&&
       reinterpret_cast<std::uintptr_t>(vector)==pairedProjectileDirection){
        if(logFile)RuntimePaths::Print(logFile,"tick=%lu event=paired-shot-direction vector=(%.3f,%.3f,%.3f)\n",
            GetTickCount(),vector[0],vector[1],vector[2]);
        return;
    }
    originalNegateVector(vector);
}
__attribute__((noinline)) void __fastcall NegateVector(float* vector,void*){
    ProjectileDirection(vector,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));
}
void __fastcall ProjectileHit(void* victim,void*,void* packet){
    // The native player-projectile handler can negate COLI.delta against
    // the view camera, which need not face the firing hand.
    const auto previous=pairedProjectileDirection;
    pairedProjectileDirection=PairedProjectileDirection(victim,packet);
    originalProjectileHit(victim,packet);
    pairedProjectileDirection=previous;
}
// Track the captive's native impact stages without changing dispatch.
void __fastcall ActorMessage(void* object,void*,unsigned id,void* first,void* second){
    const bool held=HeldObject(object);const auto command=id&0xFFFFu;
    unsigned projectile=0;ReadMemory(GameAddress::At(executable,0x5B1270),projectile);
    const bool impact=held&&(command==0x921||command==0x923||(projectile&&command==(projectile&0xFFFFu)));
    float before=0;if(impact){++current.impactMessages;ReadMemory(lease.actor.object+0x928,before);}
    originalMessage(object,id,first,second);
    if(impact&&logFile){float after=before;ReadMemory(lease.actor.object+0x928,after);
        RuntimePaths::Print(logFile,"tick=%u event=impact ref=%u message=%x hpBefore=%.2f hpAfter=%.2f\n",now,lease.actor.ref,command,before,after);}
}
void __fastcall ActorFrame(void* object,void*){
    const bool controlled=!nativeMode&&HeldObject(object)&&Same(lease.actor,true);
    // Never own an NPC animation or impersonate the paired hostage action.
    // Let the original update and its animation callbacks process real hits.
    std::uintptr_t victim=0;
    if(waiting.actor.object==reinterpret_cast<std::uintptr_t>(object)&&ReadMemory(player+0x1050,victim)&&victim==waiting.actor.object)
        EndWaiting(false,false);
    const bool exactWaiting=waiting.actor.object==reinterpret_cast<std::uintptr_t>(object)&&WaitingValid();
    const bool wait=exactWaiting&&WaitingHealthy();
    if(exactWaiting&&!wait)EndWaiting(false,false);
    if(wait){pathEnabled(object,false);moveMultiplier(object,0);}
    NativeElevator::UpdateActor(object,originalActorFrame);
    if(thread==GetCurrentThreadId()&&lease.entry.action&&reinterpret_cast<std::uintptr_t>(object)==lease.actor.object)
        StabilizeEntry();
    if(wait&&WaitingValid()){
        if(!WaitingHealthy())EndWaiting(false,false); // Preserve the game's hit/death reaction.
        else {pathEnabled(object,false);moveMultiplier(object,0);
            if(waiting.preparing)++waiting.standFrames;
            std::uintptr_t parent=0,group=0;
            if(!GroupFor(waiting.actor.object,parent,group)||parent!=waiting.parent||group!=waiting.group)EndWaiting(false);
            else {RestoreWaitingPosition(object);ApplyWaitingPose(object);}}
    }
    if(controlled&&Scene()&&Same(lease.actor,true)){
        ++current.restrainedFrames;
        pathEnabled(object,false);boidSpeed(object,0);
        setActorPose(object,lease.basis,lease.position);
        L::Actor held{};L::V point{};
        if(Describe(lease.actor.ref,held)&&BoidPosition(lease.boid,point)&&L::Length(point-held.root-lease.boidOffset)>.025f){
            float goal[3]{};Store((held.root+lease.boidOffset)*scale,goal);teleportBoid(reinterpret_cast<void*>(lease.boid),goal);}
    }
}
L::V debugHand{},debugPlayer{},debugRoot{},debugForward{};
void ObserveVictim(unsigned ref){const auto object=ref?resolve(ref):0;unsigned char state=0;
    if(object&&ReadMemory(object+0x5E2,state)&&ReadMemory(object+0x928,current.victimHealth))current.victimState=state;}
void Log(const char* event,unsigned ref){ObserveVictim(ref);
    // Release diagnostics must report the current pose, not the snapshot from
    // the acquisition attempt. Otherwise later displacement is invisible.
    L::Actor actual{};if(lease.actor.ref==ref&&Describe(ref,actual)){debugRoot=actual.root;debugForward=actual.forward;
        const auto& hand=gripFrame.hands[lease.hand];if(hand.valid&&now-gripFrame.tick<=150)debugHand=hand.position;
        float basis[9]{},root[3]{};if(ReadActorWorldRoot(player,[](auto at,auto& v){return ReadMemory(at,v);},basis,root))debugPlayer=Vector(root)*(1/scale);
    }
    const bool checkpoint=!std::strcmp(event,"native-grab")||!std::strcmp(event,"native-release-request")||
        !std::strcmp(event,"native-hit-recovery")||!std::strcmp(event,"native-entry-or-ownership-lost");
    if(auto& log=checkpoint?EventLog():logFile){RuntimePaths::Print(log,"tick=%u event=%s ref=%u candidates=%u nearestMeters=%.3f paths=%u queries=%u signals=%u scanned=%u actorRejected=%u poseRejected=%u rangeRejected=%u rearRejected=%u occluded=%u hand=(%.2f,%.2f,%.2f) hero=(%.2f,%.2f,%.2f) npcRoot=(%.2f,%.2f,%.2f) npcForward=(%.2f,%.2f,%.2f) reason=%u directMoves=%u blockedMoves=%u gap=%.3f state=%u health=%.2f\n",now,event,ref,current.candidates,current.nearestMeters,current.paths,queries.load(),querySignals.load(),current.scanned,current.actorRejected,current.poseRejected,current.rangeRejected,current.rearRejected,current.occluded,
        debugHand.x,debugHand.y,debugHand.z,debugPlayer.x,debugPlayer.y,debugPlayer.z,debugRoot.x,debugRoot.y,debugRoot.z,debugForward.x,debugForward.y,debugForward.z,engine.Snapshot().reason,current.directMoves,current.blockedMoves,current.gripGap,current.victimState,current.victimHealth);}}
struct Native final:L::Adapter {
    bool MoveFailure(const L::Actor& a,const char* event){++current.blockedMoves;Log(event,a.ref);return false;}
    bool MoveBlocked(const L::Actor& a,const char* event){++current.blockedMoves;
        if(!lease.blockLogTick||now-lease.blockLogTick>=250){Log(event,a.ref);lease.blockLogTick=now;}return true;}
    bool Find(const L::Frame& f,int hand,const L::Config& config,L::Actor& found)override{
        unsigned count=0;current.candidates=0;current.nearestMeters=-1;current.nearestRef=0;
        current.scanned=current.actorRejected=current.poseRejected=current.rangeRejected=current.rearRejected=current.occluded=0;
        debugHand=f.hands[hand].position;debugPlayer=f.playerPosition;debugRoot=debugForward={};
        if(!Scene()||!ReadMemory(data+8,count)||count>512)return false;
        float best=config.radius+.12f;bool have=false;
        for(unsigned i=0;i<count;++i){++current.scanned;std::uintptr_t object=0;if(!ReadMemory(data+0xC+i*4,object)||!Actor(object)){++current.actorRejected;continue;}
            const auto ref=reference(reinterpret_cast<void*>(object));L::Actor a{};if(!ref||!Describe(ref,a)){++current.poseRejected;continue;}++current.candidates;
            if(L::Length(L::Flat(f.playerPosition-a.root))<=config.reach)
                AcquisitionPose(a,f.hands[hand].position);
            const auto distance=L::ContactDistance(a,f.hands[hand].position);
            if(current.nearestMeters<0||distance<current.nearestMeters){current.nearestMeters=distance;current.nearestRef=ref;debugRoot=a.root;debugForward=a.forward;}
            if(distance>L::ContactRadius(a,f,config)){++current.rangeRejected;continue;}
            if(!L::CanGrab(a,f,hand,config)){++current.rearRejected;continue;}
            if(distance>best)continue;
            if(!Clear(f,a,hand)){++current.occluded;continue;}
            found=a;best=distance;have=true;}
        if(!have)Log("no-candidate",current.nearestRef);return have;
    }
    bool CanTakeOver(const L::Actor& held,const L::Frame& frame,int hand,const L::Config& config)override{
        auto actor=held;
        AcquisitionPose(actor,frame.hands[hand].position);
        return L::Adapter::CanTakeOver(actor,frame,hand,config)&&Clear(frame,actor,hand);
    }
    bool Preparing(const L::Actor& actor)const override{
        return waiting.preparing&&waiting.actor.ref==actor.ref&&waiting.actor.object==actor.object&&
            waiting.actor.model==actor.model&&now-regrabTick<=1000;
    }
    bool Begin(const L::Actor& a,int hand)override{
        std::uintptr_t native=0,parent=0,group=0,boid=0;L::Actor checked{};L::V boidPoint{};float old=0;unsigned char pf=0;
        if(!Scene()||!ReadMemory(player+0x1050,native)||(native&&(!nativeMode||native!=a.object))||!Describe(a.ref,checked)||checked.object!=a.object||checked.model!=a.model){
            Log("begin-context-rejected",a.ref);return false;}
        if(nativeMode){
            std::uintptr_t manager=0,action=0;unsigned actionId=0;
            if(!native&&(!ReadMemory(player+0x17C,manager)||!manager||!ReadMemory(manager+4,action)||
               (action&&(!ReadMemory(action+4,actionId)||actionId))))return false;
            if(waiting.actor.object==a.object){
                if(!waiting.preparing){
                    if(stopAnims&&waiting.animation)stopAnims(reinterpret_cast<void*>(a.object),false);
                    waiting.animation=0;waiting.preparing=true;regrabObject=a.object;regrabTick=now;
                    Log("regrab-standing",a.ref);return false;
                }
                if(now-regrabTick<450||waiting.standFrames<2)return false;
                EndWaiting(false);
            }
            if(regrabObject==a.object&&now-regrabTick<450)return false;
            if(releaseTicket.hero||!Slot(player,0x390,0x1F4F30)||!Slot(player,0x37C,0x1EC330))return false;
            lease={};lease.actor=a;lease.player=player;lease.tick=now;lease.signalled=true;lease.hand=static_cast<unsigned>(hand);
            if(L::LowContact(a))lease.contact.height=std::clamp(a.chest.y-a.root.y+.15f,.78f,1.44f);
            if(!native)ReadMemory(a.object+0x208,lease.voice.initialHandle);
            SampleCaptive(0,0,0,lease.upper.keys[0]);
            visualIdle=false;pairLookTurn=followingLook=false;pairStepClip=-1;pairVisualGait=0;
            lease.releaseCamera=FirstPersonBeforeShield();
            float frame[9]{},root[3]{};
            // Capture standing root/navigation clearance BEFORE the paired
            // entry animation can lower the captive. Never retain a negative
            // clearance and subsequently place the model below physical floor.
            if(ReadActorWorldRoot(a.object,[](auto at,auto& v){return ReadMemory(at,v);},frame,root)&&
               ReadMemory(a.object+0x3F4,boid)&&boid&&BoidPosition(boid,boidPoint)){
                lease.floorOffset=std::clamp(root[1]-boidPoint.y*scale,0.f,.3f*scale);lease.floorReady=true;
                PairQuery query;
                if(collision&&query.Begin(player,a.object)){Coli floor{};floor.origin[0]=root[0];floor.origin[1]=root[1]+.65f*scale;floor.origin[2]=root[2];floor.delta[1]=-1.35f*scale;
                    if(collision(reinterpret_cast<void*>(scene),&floor,0,0x16,-1,true,true)&&HostageBackGrip::Finite(floor.point,3)&&
                       std::isfinite(floor.fraction)&&floor.fraction>=0&&floor.fraction<=1&&std::fabs(root[1]-floor.point[1])<=.3f*scale)
                        lease.floorOffset=std::max(0.f,root[1]-floor.point[1]);
                }
                float avoidance=0;if(ReadMemory(boid+0x34,avoidance)&&std::isfinite(avoidance)&&avoidance>=0&&avoidance<=100){
                    lease.boid=boid;lease.oldBoidSpeed=avoidance;lease.avoidanceSaved=true;
                }
            }
            if(!native&&(hand==1||instantGrip)){
                // 600590 calls 600090 to combine/stow a left pistol, which
                // asserts that another pistol is already in the right hand.
                // Queue its exact paired action directly, preserving the free
                // left gun and the factory-owned animation/action lifetime.
                std::uintptr_t clip=0,owner=0;
                if(!ReadMemory(player+0xE64,clip)||!clip){lease={};return false;}
                const auto action=createAction(reinterpret_cast<void*>(player),NativeHostageAction::Grab);
                if(!action||!Slot(action,8,0x210E00)||!ReadMemory(action+0x10,owner)||owner!=player){lease={};return false;}
                WriteMemory(action+8,a.object);WriteMemory(action+0x0C,clip);
                queueAction(reinterpret_cast<void*>(player),reinterpret_cast<void*>(action));
            }else if(!native)startShield(reinterpret_cast<void*>(player),reinterpret_cast<void*>(a.object));
            // StartShield can queue behind its weapon-stow action. Keep the
            // grip lease until entry executes; otherwise the native hold becomes
            // orphaned before the next game tick can observe it.
            lease.entryTick=now;

            if(!NativeOwned())Log("native-entry-pending",a.ref);
            ++current.beginSignals;Log("native-grab",a.ref);return true;
        }
        if(!GroupFor(a.object,parent,group)){Log("begin-parent-unsupported",a.ref);return false;}
        if(!ReadMemory(a.object+0x3F4,boid)||!boid||!ReadMemory(boid+0x34,old)||
           !std::isfinite(old)||old<0||old>100||!ReadMemory(a.object+0x8D8,pf)||!BoidPosition(boid,boidPoint)||
           L::Length(boidPoint-a.root)>1.f){
            Log("begin-motion-unsupported",a.ref);return false;}
        lease={};lease.actor=a;lease.player=player;lease.tick=now;lease.boid=boid;lease.oldBoidSpeed=old;
        lease.parent=parent;lease.group=group;lease.oldPathEnabled=(pf&0x80)!=0;lease.signalled=true;
        lease.boidOffset=boidPoint-a.root;
        if(!ReadActorWorldRoot(group,[](std::uintptr_t at,auto& out){return ReadMemory(at,out);},lease.basis,lease.position)){lease={};return false;}
        Log("before-disarm",a.ref);disarm(reinterpret_cast<void*>(a.object));Log("after-disarm",a.ref);
        if(!Same(a,true)){End(a);return false;}
        unsigned char shield=0;
        if(!ReadMemory(a.object+0x9D9,shield)){End(a);return false;}
        // Do not leave the paired shield bit enabled during rendering/hits.
        // PerceptionScope exposes it only while OTHER NPCs observe the hero.
        // Retain the current AI path/action. Removing it can leave its script
        // waiting forever after release; only suspend path following below.
        pathEnabled(reinterpret_cast<void*>(a.object),false);boidSpeed(reinterpret_cast<void*>(a.object),0);
        lease.frozen=true;
        // Standalone physical shield: no 924 entry and no paired AI action.
        if(!Same(a,true)){End(a);return false;}
        // Do not notify the paired TakeHumanShield mission controller: this
        // hold owns only world placement and must leave hero action/input alone.
        Log("grab",a.ref);return true;
    }
    bool Read(L::Actor& a)override{lease.tick=now;ObserveVictim(a.ref);if(!Scene()||!Same(a,true))return false;
        if(nativeMode){std::uintptr_t victim=0;
            if(!ReadMemory(player+0x1050,victim)||(victim&&victim!=a.object))return false;
            if(!NativeOwned()&&lease.confirmed&&victim==0&&gripFrame.gameplay&&gripFrame.focused&&
               gripFrame.hands[lease.hand].down&&now-gripFrame.tick<=150){
                if(!lease.recoveryTick){lease.recoveryTick=now;StartWaiting(a);Log("native-hit-recovery",a.ref);}
                if(now-lease.recoveryTick<=1800){
                    const auto contact=lease.contact;
                    const auto floorReady=lease.floorReady;const auto floorOffset=lease.floorOffset;
                    const auto avoidanceSaved=lease.avoidanceSaved;const auto oldAvoidance=lease.oldBoidSpeed;const auto oldBoid=lease.boid;
                    if(Begin(a,static_cast<int>(lease.hand))){lease.contact=contact;lease.floorReady=floorReady;lease.floorOffset=floorOffset;lease.avoidanceSaved=avoidanceSaved;lease.oldBoidSpeed=oldAvoidance;lease.boid=oldBoid;}
                    L::Actor fresh{};if(!Describe(a.ref,fresh))return false;a=fresh;return true;
                }
            }
            if(!NativeOwned()&&now-lease.entryTick>2000){Log("native-entry-or-ownership-lost",a.ref);return false;}
            if(victim==a.object)lease.confirmed=true;
          }
        L::Actor updated{};if(!Describe(a.ref,updated)||updated.object!=a.object||updated.model!=a.model)return false;a=updated;return true;}
    bool Guide(const L::Actor& a,L::V target)override{
        if(nativeMode)return Same(a,true)&&NativeOwned();
        if(!L::Finite(target)||!Same(a,true)||!Scene())return MoveFailure(a,"move-context-lost");
        std::uintptr_t parent=0,group=0,boid=0;
        if(!GroupFor(a.object,parent,group)||parent!=lease.parent||group!=lease.group||
           !ReadMemory(a.object+0x3F4,boid)||boid!=lease.boid)return MoveFailure(a,"move-owner-lost");
        L::V boidPoint{};if(!BoidPosition(boid,boidPoint))return MoveFailure(a,"move-boid-unsupported");
        pathEnabled(reinterpret_cast<void*>(a.object),false);boidSpeed(reinterpret_cast<void*>(a.object),0);
        auto delta=L::Flat(target-a.root);const float distance=L::Length(delta);current.gripGap=distance;
        const bool walking=distance>=.003f;
        // Sweep a standing body's approximate width/height, with only hero
        // and victim excluded. Restore every collision flag before mutation.
        struct Exclusion {
            std::uintptr_t geometry[2]{};unsigned count=0;
            Exclusion(std::uintptr_t a,std::uintptr_t b){for(auto object:{a,b}){std::uintptr_t g=0;unsigned bits=0;
                if(ReadMemory(object+4,g)&&g&&ReadMemory(g+0x3C,bits)&&(bits&2u)){
                    geometry[count++]=g;flags(reinterpret_cast<void*>(g),0,2u);}}}
            ~Exclusion(){while(count)flags(reinterpret_cast<void*>(geometry[--count]),2u,0);}
        };
        float fraction=1;L::V next{};
        {Exclusion exclude(player,a.object);
            const L::V offsets[]{{0,.40f,0},{0,1.0f,0},{0,1.6f,0},{.20f,.9f,0},{-.20f,.9f,0},{0,.9f,.20f},{0,.9f,-.20f}};
            if(walking)for(auto offset:offsets){Coli hit{};Store((a.root+offset)*scale,hit.origin);Store(delta*scale,hit.delta);
                if(collision(reinterpret_cast<void*>(scene),&hit,0,2,-1,true,true)){
                    if(!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1)return MoveFailure(a,"move-sweep-invalid");
                    fraction=std::min(fraction,std::max(0.f,hit.fraction-.025f/distance));}}
            // Advance to the safe contact rather than rejecting the entire
            // step. Short floor changes are handled by the ground probe.
            if(fraction<=0)return MoveBlocked(a,"move-wall");
            next=a.root+delta*fraction;
            // Navigation's floor point can sit below the rendered root.
            // Probe that point, then restore the captured model offset.
            Coli floor{};Store((next+lease.boidOffset+L::V{0,.65f,0})*scale,floor.origin);Store(L::V{0,-1.35f*scale,0},floor.delta);
            if(!collision(reinterpret_cast<void*>(scene),&floor,0,2,-1,true,true)||!L::Finite(Vector(floor.point))||
               !std::isfinite(floor.fraction)||floor.fraction<0||floor.fraction>1)return MoveBlocked(a,"move-floor-missing");
            const float height=floor.point[1]/scale-lease.boidOffset.y;
            if(std::abs(height-a.root.y)>.50f)return MoveBlocked(a,"move-floor-step");
            next.y=height;
        }
        if(!Same(a,true)||!Scene())return MoveFailure(a,"move-context-lost");
        float basis[9]{},position[3]{};
        if(!ReadActorWorldRoot(group,[](std::uintptr_t at,auto& out){return ReadMemory(at,out);},basis,position))return MoveFailure(a,"move-parent-unreadable");
        // Moving only the render group is undone by the next native NPC
        // update. Relocate its authoritative boid + navigation tracker too,
        // preserving the initial animation/root offset (including floor Y).
        float goal[3]{};Store((next+lease.boidOffset)*scale,goal);
        // Native callers (5051F0, 64286C, 6A3ED6) ignore AL. A false flag
        // does not prove the position stayed unchanged. Check the resulting
        // navigation point instead, including normal projection onto the floor.
        const auto previousBoidPoint=boidPoint;
        const bool nativeFlag=teleportBoid(reinterpret_cast<void*>(boid),goal);
        if(!Same(a,true)||!Scene()||!BoidPosition(boid,boidPoint))return MoveFailure(a,"move-navigation-lost");
        if(walking&&L::Length(L::Flat(boidPoint-previousBoidPoint))<.001f)
            return MoveBlocked(a,"move-navigation-stationary");
        const auto error=boidPoint-Vector(goal)*(1/scale);
        if(L::Length(L::Flat(error))>.20f||std::abs(error.y)>.50f){
            if(logFile){RuntimePaths::Print(logFile,"tick=%u event=move-navigation-result ref=%u flag=%u goal=(%.3f,%.3f,%.3f) actual=(%.3f,%.3f,%.3f)\n",
                now,a.ref,unsigned(nativeFlag),goal[0]/scale,goal[1]/scale,goal[2]/scale,boidPoint.x,boidPoint.y,boidPoint.z);}
            float rollback[3]{};Store(previousBoidPoint*scale,rollback);
            teleportBoid(reinterpret_cast<void*>(boid),rollback);
            return MoveBlocked(a,"move-navigation-position");}
        // Keep render and navigation at the same projected floor point.
        // Probe the actual world floor even when the hand is stationary,
        // rather than retaining an unsupported height indefinitely.
        next=boidPoint-lease.boidOffset;
        const auto displacement=(next-a.root)*scale;
        position[0]+=displacement.x;position[1]+=displacement.y;position[2]+=displacement.z;
        std::memcpy(lease.position,position,sizeof(position));
        setActorPose(reinterpret_cast<void*>(a.object),lease.basis,position);
        L::Actor actual{};
        if(!Same(a,true)||!Describe(a.ref,actual)||L::Length(actual.root-next)>.025f)return MoveFailure(a,"move-model-position");
        ++current.directMoves;current.gripGap=L::Length(L::Flat(target-actual.root));return true;
    }
    void End(const L::Actor& a)override{
        const bool same=Same(a,false);lease.releasing=true;lease.signalled=false;
        if(nativeMode){
            if(same&&lease.avoidanceSaved){std::uintptr_t boid=0;
                if(ReadMemory(a.object+0x3F4,boid)&&boid==lease.boid)boidSpeed(reinterpret_cast<void*>(a.object),lease.oldBoidSpeed);}
            const bool fatal=lease.actor.ref==a.ref&&lease.actor.object==a.object&&Scene()&&IncapacitatedVictim(a);
            if((same||fatal)&&lease.player==player){releaseTicket={a,player,0,now,lease.releaseAnchor,lease.releaseCamera,fatal,false,lease.confirmed};++current.endSignals;ServiceRelease();}
            Log("native-release-request",a.ref);lease={};return;
        }


        // No 92D/92E exit: these queue scripted incapacitation after release.

        if(same&&Same(a,false)){std::uintptr_t boid=0;float actual=0;unsigned char pf=0;
            if(lease.frozen&&Same(a,true)&&ReadMemory(a.object+0x3F4,boid)&&boid==lease.boid){
                if(ReadMemory(boid+0x34,actual)&&actual==0)boidSpeed(reinterpret_cast<void*>(a.object),lease.oldBoidSpeed);
                if(ReadMemory(a.object+0x8D8,pf)&&!(pf&0x80))pathEnabled(reinterpret_cast<void*>(a.object),lease.oldPathEnabled);}
        }
        // The captive directly experienced the assault, even if no guard saw
        // it. Feed the verified interpreted attack event to its ordinary AI,
        // after freeing movement/pose; do not use paired 92D/92E takedowns.
        if(same)NotifyReleased(a);
        Log("release",a.ref);lease={};
    }
} native;
}
bool Initialize(std::uintptr_t exe,const wchar_t* ini,float units){
    if(installed)return executable==exe;executable=exe;scale=units;
    if(!exe||!std::isfinite(units)||units<10||units>1000)return false;
    const auto failure=[&](const char* stage,std::uintptr_t address,int status){
        if(!ini)return;
        if(FILE* log=RuntimePaths::OpenLog(RuntimePaths::FromFile(ini,L"hostage-init.log"))){
            std::fprintf(log,"%s address=%08lX status=%d\n",stage,static_cast<unsigned long>(address),status);
            std::fclose(log);
        }
    };
    const auto create=[&](void* target,void* detour,void** original){
        const auto status=MH_CreateHook(target,detour,original);
        if(status!=MH_OK)failure("create hook",reinterpret_cast<std::uintptr_t>(target),status);
        return status;
    };
    const auto enable=[&](void* target){
        const auto status=MH_EnableHook(target);
        if(status!=MH_OK)failure("enable hook",reinterpret_cast<std::uintptr_t>(target),status);
        return status;
    };
    for(const auto& p:{std::pair<unsigned,const char*>{0x2A8CA0,"a13c0882008b88400a00008b8950100000e90acf"},
        {0xE7770,"538b5c240856578b7c24148bf1"},{0x1059F0,"a054be970083ec54a801"},
        {0x116990,"8b4904e8a8bcf1ff8b108bc8ffa29c"},{0x1051F0,"83ec0c56578b7c241c8bf18b4c2418"},
        {0x1024B0,"8a81d80800008a542404247fc0e2070ac2"},
        {0x102B30,"8b81f403000085c074078b4c2404894834"},
        {0x186950,"5153558be9d9451c8b4c2410d9018b5518"},
        {0x23E1C0,"81ec4c01000055568bf18a96d9090000"},
        {0x23BCC0,"81ec70010000568bf1f686d909000004"},
        {0x23C8B0,"a13c088200568bf18b88480a000085c9"},
        {0x102460,"d94424045683ec08"},{0x105970,"8a442404568bf18a4c240c"},
        {0x119A60,"83ec0856578bf18b0d20088200"},{0x102A80,"56578b7c240c85ff8bf1"},
        {0x200590,"568bf18b06ff9094030000"},{0x210F20,"51568bf18b460885c0"},
        {0x11C140,"81c1480300008b01ff600c"},
        {0x119A60,"83ec0856578bf18b0d20088200"},{0x18CB30,"51568bf18b4608a804"},{0x189C60,"dd0588e375008bd1d9fa"},{0x21D2A0,"83ec24568bf18d4c2404"},{0x1E5E30,"56578bf9e857b4ffff"},{0x220810,"83ec0c5355568bf18b4e388b01ff5034"},
        {0x1183A0,"51568bf18b466c85c0"},{0x102460,"d94424045683ec08"},
        {0x119AE0,"518b442408568bf1"},{0x116080,"558b6c240885ed56"},
        {0x210E00,"51568bf18b460885c057"},{0x209CD0,"81ecbc000000568bf18b4e08"},{0x210FB0,"568bf18b4e10680000803f"},{0x1F4F30,"6aff6833567300"},
        {0x1EC330,"8b44240485c07501cc8b897c010000"},
        {0x116870,"568b74240885f6"},{0xFD330,"8b41048b503cc1ea0a"},{0x33FC0,"8b54240483ec185556"}})
        if(!Prefix(p.first,p.second)){failure("prefix mismatch (legacy RVA)",p.first,0);return false;}
    resolve=reinterpret_cast<ResolveFn>(GameAddress::At(exe,0xE5BE0));reference=reinterpret_cast<RefFn>(GameAddress::At(exe,0xE5BC0));
    stop=reinterpret_cast<StopFn>(GameAddress::At(exe,0x105970));
    disarm=reinterpret_cast<DisarmFn>(GameAddress::At(exe,0x23C8B0));
    setActorPose=reinterpret_cast<SetPoseFn>(GameAddress::At(exe,0x116990));pathEnabled=reinterpret_cast<PathEnabledFn>(GameAddress::At(exe,0x1024B0));boidSpeed=reinterpret_cast<SpeedFn>(GameAddress::At(exe,0x102B30));
    teleportBoid=reinterpret_cast<TeleportFn>(GameAddress::At(exe,0x186950));
    collision=reinterpret_cast<CollisionFn>(GameAddress::At(exe,0xFD330));flags=reinterpret_cast<FlagsFn>(GameAddress::At(exe,0x33FC0));
    nativeMode=GetPrivateProfileIntW(L"Interaction",L"HostageNative",1,ini)!=0;
    if(nativeMode){
        rightItem=reinterpret_cast<RightItemFn>(GameAddress::At(exe,0x11C140));
        startShield=reinterpret_cast<StartShieldFn>(GameAddress::At(exe,0x200590));
        createAction=reinterpret_cast<CreateActionFn>(GameAddress::At(exe,0x1F4F30));queueAction=reinterpret_cast<QueueActionFn>(GameAddress::At(exe,0x1EC330));
        releaseCleanup=reinterpret_cast<CleanupFn>(GameAddress::At(exe,0x210FB0));
        if((GameAddress::SelectedKind()==GameProfile::Kind::Legacy||GameAddress::IsSteam())&&Prefix(0xC3970,"8b0185c0741d8b0d")&&
           Prefix(0x11D680,"8b810802000085c07503")&&Prefix(0x237440,"8b5424088b016a006a00")){
            voiceSlot=reinterpret_cast<VoiceSlotFn>(GameAddress::At(exe,0xC3970));
            isSpeaking=reinterpret_cast<SpeakingFn>(GameAddress::At(exe,0x11D680));
            playSpeech=reinterpret_cast<PlaySpeechFn>(GameAddress::At(exe,0x237440));
        }
        // Identical position-independent prefixes in the supported native
        // layouts. The base addresses are translated by GameAddress.
        constexpr unsigned char setTargetEntry[]{0x8B,0x44,0x24,0x04,0x85,0xC0,0x75,0x11,0x8B,0x91,0x50,0x10,0,0};
        constexpr unsigned char leaveCameraEntry[]{0x8A,0x81,0xF5,0x0F,0,0,0x84,0xC0,0xC6,0x81,0x4D,0x10,0,0,1};
        unsigned char targetBytes[sizeof(setTargetEntry)]{},cameraBytes[sizeof(leaveCameraEntry)]{};
        const auto target=GameAddress::At(exe,0x1EEE90),leave=GameAddress::At(exe,0x1F1880);
        if(ReadMemory(target,targetBytes)&&!std::memcmp(targetBytes,setTargetEntry,sizeof(setTargetEntry)))
            setShieldTarget=reinterpret_cast<StartShieldFn>(target);
        if(ReadMemory(leave,cameraBytes)&&!std::memcmp(cameraBytes,leaveCameraEntry,sizeof(leaveCameraEntry)))
            leaveForcedCamera=reinterpret_cast<LeaveForcedCameraFn>(leave);
    }
    releaseDelay=std::min(15000u,static_cast<unsigned>(GetPrivateProfileIntW(L"Interaction",L"HostageReleaseDelayMilliseconds",6000,ini)));
    releaseDelayMax=std::clamp(GetPrivateProfileIntW(L"Interaction",L"HostageReleaseDelayMaxMilliseconds",10000,ini),releaseDelay,15000u);
    releaseDistance=std::clamp(GetPrivateProfileIntW(L"Interaction",L"HostageReleaseDistanceCentimeters",180,ini),50u,500u)*.01f;
    releasePose=GetPrivateProfileIntW(L"Interaction",L"HostageReleaseCrouch",1,ini)!=0;
    instantGrip=GetPrivateProfileIntW(L"Interaction",L"HostageInstantGrip",1,ini)!=0;
    sampleClip=reinterpret_cast<SampleClipFn>(GameAddress::At(exe,0x18CB30));initSample=reinterpret_cast<InitSampleFn>(GameAddress::At(exe,0x189C60));
    fitSample=reinterpret_cast<FitSampleFn>(GameAddress::At(exe,0x18E150));
    moveMultiplier=reinterpret_cast<SpeedFn>(GameAddress::At(exe,0x102460));stopAnims=reinterpret_cast<StopAnimsFn>(GameAddress::At(exe,0x1183A0));
    findAnim=reinterpret_cast<FindAnimFn>(GameAddress::At(exe,0x119AE0));blendPose=reinterpret_cast<BlendPoseFn>(GameAddress::At(exe,0x116080));
    configuredGrab=GetPrivateProfileIntW(L"Interaction",L"HostageGrab",1,ini)!=0;
    HostageFightGuard::Install(exe);
    {
        const auto target=reinterpret_cast<void*>(GameAddress::At(exe,0x23E1C0));
        if(create(target,reinterpret_cast<void*>(&ActorFrame),reinterpret_cast<void**>(&originalActorFrame))!=MH_OK)return false;
        if(enable(target)!=MH_OK){MH_RemoveHook(target);return false;}
    }
    {const auto target=reinterpret_cast<void*>(GameAddress::At(exe,0x23E1C0));
        const auto messageTarget=reinterpret_cast<void*>(GameAddress::At(exe,0xE7770));
        const auto made=create(messageTarget,reinterpret_cast<void*>(&ActorMessage),reinterpret_cast<void**>(&originalMessage));
        if(made!=MH_OK||enable(messageTarget)!=MH_OK){
            if(made==MH_OK)MH_RemoveHook(messageTarget);
            MH_DisableHook(target);MH_RemoveHook(target);return false;}
        if(nativeMode){const auto releaseTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x210F20));
            const auto created=create(releaseTarget,reinterpret_cast<void*>(&ReleaseExecute),reinterpret_cast<void**>(&originalReleaseExecute));
            if(created!=MH_OK||enable(releaseTarget)!=MH_OK){
                if(created==MH_OK)MH_RemoveHook(releaseTarget);
                MH_DisableHook(messageTarget);MH_RemoveHook(messageTarget);MH_DisableHook(target);MH_RemoveHook(target);return false;}
            const auto terminateTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x210FB0));
            const auto cleanupCreated=create(terminateTarget,reinterpret_cast<void*>(&ReleaseTerminate),reinterpret_cast<void**>(&releaseCleanup));
            if(cleanupCreated!=MH_OK||enable(terminateTarget)!=MH_OK){
                if(cleanupCreated==MH_OK)MH_RemoveHook(terminateTarget);
                MH_DisableHook(releaseTarget);MH_RemoveHook(releaseTarget);
                MH_DisableHook(messageTarget);MH_RemoveHook(messageTarget);MH_DisableHook(target);MH_RemoveHook(target);return false;}}
        if(nativeMode){const auto movementTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x1E5E30));
            const auto madeMovement=create(movementTarget,reinterpret_cast<void*>(&ShieldMovement),reinterpret_cast<void**>(&originalShieldMovement));
            if(madeMovement!=MH_OK||enable(movementTarget)!=MH_OK){
                if(madeMovement==MH_OK)MH_RemoveHook(movementTarget);
                for(const auto rva:{0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                    MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}
                return false;}}
        if(nativeMode){const auto directionTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x220810));
            const auto madeDirection=create(directionTarget,reinterpret_cast<void*>(&ShieldDirection),reinterpret_cast<void**>(&originalShieldDirection));
            if(madeDirection!=MH_OK||enable(directionTarget)!=MH_OK){
                if(madeDirection==MH_OK)MH_RemoveHook(directionTarget);
                for(const auto rva:{0x1E5E30u,0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                    MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}
                return false;}}
        if(nativeMode){const auto pairTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x21D2A0));
            const auto created=create(pairTarget,reinterpret_cast<void*>(&PairOffset),reinterpret_cast<void**>(&originalPairOffset));
            if(created!=MH_OK||enable(pairTarget)!=MH_OK){
                if(created==MH_OK)MH_RemoveHook(pairTarget);
                for(const auto rva:{0x220810u,0x1E5E30u,0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                    MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}return false;}}
        if(nativeMode){const auto ikTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x23BCC0));
            const auto created=create(ikTarget,reinterpret_cast<void*>(&PairedIK),reinterpret_cast<void**>(&originalPairedIK));
            if(created!=MH_OK||enable(ikTarget)!=MH_OK){
                if(created==MH_OK)MH_RemoveHook(ikTarget);
                for(const auto rva:{0x21D2A0u,0x220810u,0x1E5E30u,0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                    MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}return false;}}
        if(nativeMode){const auto clipTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x119A60));
            const auto created=create(clipTarget,reinterpret_cast<void*>(&ClipById),reinterpret_cast<void**>(&originalClipById));
            if(created!=MH_OK||enable(clipTarget)!=MH_OK){
                if(created==MH_OK)MH_RemoveHook(clipTarget);
                for(const auto rva:{0x23BCC0u,0x21D2A0u,0x220810u,0x1E5E30u,0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                    MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}return false;}}
        if(nativeMode){const auto poseTarget=reinterpret_cast<void*>(GameAddress::At(exe,0x1051F0));
            const auto created=create(poseTarget,reinterpret_cast<void*>(&PairPose),reinterpret_cast<void**>(&originalPairPose));
            if(created!=MH_OK||enable(poseTarget)!=MH_OK){
                if(created==MH_OK)MH_RemoveHook(poseTarget);
                for(const auto rva:{0x119A60u,0x23BCC0u,0x21D2A0u,0x220810u,0x1E5E30u,0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                    MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}return false;}}
        if(nativeMode){
            for(const auto& hook:{std::pair<unsigned,void*>{0x209CD0,reinterpret_cast<void*>(&PairAlign)},
                                 {0x210E00,reinterpret_cast<void*>(&GrabExecute)}}){
                void** original=hook.first==0x209CD0?reinterpret_cast<void**>(&originalPairAlign):reinterpret_cast<void**>(&originalGrabExecute);
                const auto target=reinterpret_cast<void*>(GameAddress::At(exe,hook.first));const auto made=create(target,hook.second,original);
                if(made!=MH_OK||enable(target)!=MH_OK){
                    if(made==MH_OK)MH_RemoveHook(target);
                    for(const auto rva:{0x209CD0u,0x1051F0u,0x119A60u,0x23BCC0u,0x21D2A0u,0x220810u,0x1E5E30u,0x210FB0u,0x210F20u,0xE7770u,0x23E1C0u}){
                        MH_DisableHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(exe,rva)));}return false;
                }
            }
        }
        if(ini){
            logFile=RuntimePaths::OpenLog(RuntimePaths::TraceFromFile(ini,L"hostage-grab.log"));
            if(!logFile&&nativeMode)eventsFile=RuntimePaths::OpenLog(RuntimePaths::FromFile(ini,L"hostage-grab.log"));
        }
        if(nativeMode&&Prefix(0x23D5B0,"83ec5c5356578b7c246c8b470c")&&
           Prefix(0x36270,"d901d9e0d919d94104d9e0d95904")&&
           Prefix(0x23D6F2,"8b0f83c10ce8")&&Prefix(0x23D6FC,"8a863f0a00000ac3")){
            const auto call=GameAddress::At(exe,0x23D6F7);
            const auto target=reinterpret_cast<void*>(GameAddress::At(exe,0x36270));
            const auto receiver=reinterpret_cast<void*>(GameAddress::At(exe,0x23D5B0));
            std::int32_t displacement=0;
            if(call&&ReadMemory(call+1,displacement)&&call+5+displacement==reinterpret_cast<std::uintptr_t>(target)&&
               MH_CreateHook(target,reinterpret_cast<void*>(&NegateVector),reinterpret_cast<void**>(&originalNegateVector))==MH_OK){
                projectileNegateReturn=call+5;
                const bool created=MH_CreateHook(receiver,reinterpret_cast<void*>(&ProjectileHit),
                    reinterpret_cast<void**>(&originalProjectileHit))==MH_OK;
                if(!created||MH_EnableHook(target)!=MH_OK||MH_EnableHook(receiver)!=MH_OK){
                    if(created)MH_RemoveHook(receiver);
                    MH_RemoveHook(target);projectileNegateReturn=0;
                }
            }
        }
        if(nativeMode&&Prefix(0x220D50,"568bf18b869805000085c0740a")&&
           Prefix(0x230782,"e8c905ffff5b5f5ec20800")){
            const auto target=reinterpret_cast<void*>(GameAddress::At(exe,0x220D50));
            if(MH_CreateHook(target,reinterpret_cast<void*>(&ShieldReloadDown),reinterpret_cast<void**>(&originalShieldReloadDown))==MH_OK&&
               MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalShieldReloadDown=nullptr;}
        }
        if(nativeMode&&instantGrip&&Prefix(0x119610,"51558b6c240c85ed568bf1")&&
           Prefix(0x11993B,"8b566cc744173400000000")&&
           Prefix(0x210E38,"ff92f401000033d25252")&&Prefix(0x210EC9,"ff92f40100008b4e088b01")&&
           Prefix(0x102AFF,"5b5f5ec21400")){
            const auto target=reinterpret_cast<void*>(GameAddress::At(exe,0x119610));
            if(MH_CreateHook(target,reinterpret_cast<void*>(&EntryAnimation),reinterpret_cast<void**>(&originalPlayAnimation))==MH_OK&&
               MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalPlayAnimation=nullptr;}
        }
        if(nativeMode&&instantGrip&&Prefix(0x1F86D0,"5356578bf18b066a03ff9028060000")&&
           Prefix(0x1290A0,"ff92040600008b168d442404")){
            const auto target=reinterpret_cast<void*>(GameAddress::At(exe,0x1F86D0));
            if(MH_CreateHook(target,reinterpret_cast<void*>(&EntryMovement),reinterpret_cast<void**>(&originalEntryMovement))==MH_OK&&
               MH_EnableHook(target)!=MH_OK)MH_RemoveHook(target);
        }}
    enabled=true;installed=true;
    current.installed=installed;
    current.enabled=VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::HostageGrab,configuredGrab);
    current.nativeMode=nativeMode;
    AcquireSRWLockExclusive(&lock);published=current;ReleaseSRWLockExclusive(&lock);
    return true;
}
static void PreviewGrip(const L::Frame& frame){
    current.hintRef=0;current.hintHand=-1;
    struct Cache {
        std::uintptr_t player=0,scene=0;
        std::uint64_t generation=0;
        std::uint32_t calibration=0,tick=0;
        unsigned hands=0;
        L::Actor actor[2]{};
    };
    static Cache preview;
    unsigned hands=0;
    if(frame.preview&&frame.enabled&&frame.gameplay&&frame.focused&&!frame.suspended&&
       !current.grip.ownedMask&&!lease.signalled&&!releaseTicket.hero)
        for(unsigned h=0;h<2;++h){
            const auto& hand=frame.hands[h];
            if(hand.valid&&hand.available&&hand.gripFresh&&!hand.down)hands|=1u<<h;
        }
    if(!hands){preview.hands=0;return;}
    if(preview.player!=frame.player||preview.scene!=scene||preview.generation!=frame.generation||
       preview.calibration!=frame.calibration||preview.hands!=hands||now-preview.tick>=125){
        preview={frame.player,scene,frame.generation,frame.calibration,now,hands,{}};
        std::uintptr_t actors[512]{};
        unsigned count=0;
        SIZE_T copied=0;
        if(!ReadMemory(data+8,count)||!count||count>std::size(actors)||
           !ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(data+0xC),actors,count*sizeof(actors[0]),&copied)||
           copied!=count*sizeof(actors[0]))return;

        float best[2]{engine.config.radius+.12f,engine.config.radius+.12f};
        const float reach=engine.config.reach+1.f;
        for(unsigned i=0;i<count;++i){
            const auto object=actors[i];
            if(!object||object==player)continue;
            float cachedRoot[3]{};
            // Screen out distant actors using the native cached world point.
            // Moving and crouched targets still use the live pose for contact.
            if(ReadMemory(object+0x414,cachedRoot)&&L::Finite(Vector(cachedRoot))){
                const auto delta=L::Flat(Vector(cachedRoot)*(1/scale)-frame.playerPosition);
                if(delta.x*delta.x+delta.z*delta.z>reach*reach)continue;
            }
            if(!Actor(object))continue;
            const auto ref=reference(reinterpret_cast<void*>(object));
            L::Actor actor{};
            if(!ref||!Describe(ref,actor)||L::Length(L::Flat(frame.playerPosition-actor.root))>engine.config.reach)continue;
            for(unsigned h=0;h<2;++h)if(hands&(1u<<h)){
                auto candidate=actor;
                AcquisitionPose(candidate,frame.hands[h].position);
                const auto distance=L::ContactDistance(candidate,frame.hands[h].position);
                if(distance>=best[h]||!L::CanGrab(candidate,frame,h,engine.config)||!Clear(frame,candidate,h))continue;
                best[h]=distance;preview.actor[h]=candidate;
            }
        }
    }
    float best=engine.config.radius+.12f;
    for(unsigned h=0;h<2;++h)if(hands&(1u<<h)){
        const auto& candidate=preview.actor[h];
        if(!L::CanGrab(candidate,frame,h,engine.config))continue;
        const auto distance=L::ContactDistance(candidate,frame.hands[h].position);
        if(distance>=best)continue;
        best=distance;current.hintRef=candidate.ref;current.hintHand=int(h);
    }
}
void Tick(const L::Frame& input){if(!installed)return;const auto caller=GetCurrentThreadId();if(thread&&thread!=caller)return;thread=caller;
    requestedMovement=input.movement;movementValid=input.movementValid;movementTick=input.tick;
    pairInputValid=input.pairInputValid;requestedTurn=input.turn;requestedLook=input.look;
    const bool grabEnabled=VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::HostageGrab,configuredGrab);
    now=input.tick;gripFrame=input;auto f=input;f.nativePair=nativeMode;
    // Suspend an existing grip while the pause menu owns input. On
    // resuming with the option off, the engine completes its normal release.
    f.enabled=f.enabled&&(grabEnabled||(f.suspended&&lease.signalled));
    if(f.suspended&&lease.actor.ref)lease.tick=now;
    if(f.player!=player){player=f.player;scene=0;viewScene=0;releaseTicket={};current.nativeActive=false;}if(!lease.actor.ref)scene=0;
    if(f.enabled&&!Scene())f.gameplay=false;
    if(nativeMode)StabilizeEntry();
    if(f.enabled&&f.gameplay){float basis[9]{},position[3]{};
        if(ReadActorWorldRoot(player,[](std::uintptr_t at,auto& out){return ReadMemory(at,out);},basis,position))
            f.playerPosition=Vector(position)*(1/scale);
        else f.gameplay=false;}
    const auto owned=engine.Snapshot().ownedMask;
    if(owned&&!nativeMode){const unsigned hand=(owned&1)?0:1;debugHand=f.hands[hand].position;debugPlayer=f.playerPosition;
        if(f.hands[hand].valid&&f.hands[hand].down&&L::CaptiveFacing(f.playerPosition,f.hands[hand].position,lease.basis))++current.facingUpdates;}
    if(nativeMode){
        if(lease.signalled&&Scene()&&IncapacitatedVictim(lease.actor))engine.Invalidate(native,lease.actor.ref);
        ServiceRelease();UpdateWaiting(f.suspended);
    }
    engine.Tick(f,native);current.grip=engine.Snapshot();current.installed=installed;current.enabled=grabEnabled;current.nativeMode=nativeMode;
    PreviewGrip(f);
    if(!pairInputValid||!movementValid)lease.walk={};
    SpeakOnGrab();
    CaptureUpperAnimation();
    unsigned char forced=0;
    if(current.nativeActive&&!lease.signalled&&!releaseTicket.hero&&!NativeOwned()&&Scene()&&viewScene==scene)
        if(HostageRecovery::ClearForced(executable,player,[](std::uintptr_t at,auto& value){return ReadMemory(at,value);},
            [](std::uintptr_t at,const auto& value){return WriteMemory(at,value);})&&logFile){
            RuntimePaths::Print(logFile,"tick=%u event=native-camera-recovered\n",now);
        }
    const bool finishingView=current.nativeActive&&Scene()&&viewScene==scene&&ReadMemory(player+0xFF5,forced)&&forced;
    current.nativeActive=nativeMode&&(lease.signalled||releaseTicket.hero==player||NativeOwned()||finishingView);viewScene=current.nativeActive?scene:0;
    if(nativeMode&&current.grip.ownedMask){
        lease.hand=(current.grip.ownedMask&1u)?0u:1u;
        float height=0,depth=0;
        if(!f.suspended&&LinkedPair()&&ReadUpperSpine(lease.actor.model,height,depth))
            lease.contact.FollowUpperSpine(now,height,depth);
        L::Actor captive{};
        if(Describe(current.grip.ref,captive)){
            current.nativeRoot=captive.root;
            if(!f.suspended)lease.contact.FollowFloor(now,captive.root.y);
        }
    }
    UpdatePairGrip(f);
    current.queries=queries.load();current.querySignals=querySignals.load();
    AcquireSRWLockExclusive(&lock);published=current;ReleaseSRWLockExclusive(&lock);
}
bool ContactFrame(std::uintptr_t who,float basis[9],float root[3],std::uintptr_t* model){
    // The first draw after the verified NPC link already needs the contact,
    // even if the final grab action still owns the queue for this frame.
    if(who!=player||!enabled||!nativeMode||thread!=GetCurrentThreadId()||!LinkedPair()||
       !ReadRoot(lease.actor.object,basis,root)||!HostageBackGrip::Upright(basis))return false;
    if(model)*model=lease.actor.model;
    return true;
}
bool BackContact(std::uintptr_t who,float point[3],float* wristYaw){
    float basis[9]{},root[3]{};
    if(!ContactFrame(who,basis,root))return false;
    if(wristYaw)*wristYaw=lease.gripMotion.wristYaw;
    return lease.contact.World(basis,root,scale,point);
}
int VisualHand(std::uintptr_t model){
    if(!enabled||!nativeMode||thread!=GetCurrentThreadId()||lease.actor.model!=model||!LinkedPair())return -1;
    const auto tick=GetTickCount();
    const bool fresh=tick-movementTick<=100;
    return static_cast<int>(lease.hand|(fresh&&visualIdle&&tick-lease.entryTick>500?4u:0u)|(fresh?pairVisualGait<<3:0u));
}
bool UpperAnimation(std::uintptr_t model,std::uint32_t frame,CaptiveAnimation::Pose& pose){
    const auto view=VisualHand(model);
    if(view<0)return false;
    if(lease.upper.start){
        const auto tick=GetTickCount();
        if(!lease.upper.visible&&logFile)RuntimePaths::Print(logFile,"tick=%lu event=native-surrender-visible\n",tick);
        const auto gait=static_cast<unsigned>(view)>>3;
        const bool extraPose=lease.upper.alternateWeight>0;
        const bool walking=lease.walkedAt&&tick-lease.walkedAt<=100;
        lease.upper.Advance(frame,tick,walking);
        if(!extraPose&&lease.upper.alternateWeight>0)if(auto& log=EventLog())RuntimePaths::Print(log,
            "tick=%lu event=native-surrender-variation ref=%u gait=%u\n",tick,lease.actor.ref,gait);
        if(lease.upper.Sample(lease.upper.start+lease.upper.elapsed,pose))return true;
    }
    if(lease.upper.keys[0].count&&now-lease.entryTick<350){pose=lease.upper.keys[0];return true;}
    return false;
}
Stats Snapshot(){AcquireSRWLockShared(&lock);const auto s=published;ReleaseSRWLockShared(&lock);return s;}
}
