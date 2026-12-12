#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include "native_elevator.hpp"
#include "body_grab.hpp"
#include "../../src/elevator_transport.hpp"
#include <cstring>
#include <algorithm>
#include <atomic>
// NPC recovery only. Native ragdoll integration, floor collisions, AI,
// animation and ordinary walking keep their original update. The lease is
// acquired from the native B20/B40 elevator REF while the actor is standing.
namespace NativeElevator {namespace {
using Update=void(__thiscall*)(void*);
using Resolve=std::uintptr_t(__cdecl*)(unsigned);
using Ref=unsigned(__thiscall*)(void*);
using Root=void(__thiscall*)(void*,const float*,const float*);
using Nav=void(__thiscall*)(void*,const float*);
std::uintptr_t exe=0;float scale=100;
std::atomic<unsigned> observed{0},recoveries{0},corrections{0},rejected{0};
struct Lease {std::uintptr_t actor=0,scene=0;unsigned ref=0,tick=0,until=0;
    ElevatorTransport::Carrier carrier{};float clearance=0;bool down=false,recovering=false;} leases[128];
template<class T>bool Read(std::uintptr_t at,T& v){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&v,sizeof(v),&n)&&n==sizeof(v);}
const auto reader=[](auto at,auto& value){return Read(at,value);};
std::uintptr_t Lookup(unsigned ref){return ref?reinterpret_cast<Resolve>(GameAddress::At(exe,0xE5BE0))(ref):0;}
bool Slot(std::uintptr_t object,unsigned offset,unsigned rva){std::uintptr_t table=0,fn=0;return object&&Read(object,table)&&table>=GameAddress::At(exe,0x340000)&&table<GameAddress::At(exe,0x420000)&&Read(table+offset,fn)&&fn==GameAddress::At(exe,rva);}
bool Scene(std::uintptr_t& hero,std::uintptr_t& root){std::uintptr_t data=0,system=0,engine=0,refs=0;unsigned char paused=1,cinematic=1;
    return Read(GameAddress::At(exe,0x4BA0C0),refs)&&refs&&Read(GameAddress::At(exe,0x42083C),data)&&data&&Read(data+0xA40,hero)&&hero&&Read(hero+0x88,cinematic)&&!cinematic&&
        Read(GameAddress::At(exe,0x420820),system)&&system&&Read(system+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0xBC,paused)&&!paused&&Read(engine+0x90,root)&&root;
}
bool Down(std::uintptr_t actor,bool& down){unsigned char state=0,active=0;std::uintptr_t modifier=0,ragdoll=0;float hp=0;
    if(!Read(actor+0x5E2,state)||(state!=1&&state!=2)||!Read(actor+0x928,hp)||!std::isfinite(hp)||hp<=0||
       !Read(actor+0x84,modifier)||!modifier||!Read(modifier+0x308,ragdoll))return false;
    if(ragdoll&&(!Read(ragdoll+0x21B,active)||active>1))return false;
    down=state==2||active!=0;return true;
}
bool Within(const ElevatorTransport::Carrier& carrier,const float position[3]){
    // Membership comes from native geometry, not from this fallback. The
    // horizontal bound only ends an existing recovery lease when leaving.
    std::uintptr_t geometry=0;float extents[3]{};
    if(!Read(carrier.object+4,geometry)||!geometry||!Read(geometry+0x40,extents)||!ElevatorTransport::Finite(extents))return false;
    for(unsigned a:{0u,2u}){const float reach=std::clamp(std::fabs(extents[a])+.2f*scale,.5f*scale,5.f*scale);
        if(std::fabs(position[a]-carrier.position[a])>reach)return false;}
    return true;
}
Lease* Find(std::uintptr_t actor,unsigned ref,std::uintptr_t scene,unsigned now){Lease* free=nullptr;
    for(auto& lease:leases){if(lease.actor==actor&&lease.ref==ref&&lease.scene==scene)return &lease;
        if(!lease.ref||lease.scene!=scene||now-lease.tick>10000)free=&lease;}
    if(free){*free={};free->actor=actor;free->ref=ref;free->scene=scene;}return free;
}
void Process(void* object,Update original){
    const auto actor=reinterpret_cast<std::uintptr_t>(object);
    unsigned contact=0,attached=0;bool leased=false;
    for(const auto& lease:leases)if(lease.actor==actor){leased=true;break;}
    // Ordinary NPCs outside elevators need no scene/REF/navigation queries.
    if(!Read(actor+0xB40,contact)||!Read(actor+0xB20,attached)||(!contact&&!attached&&!leased)){original(object);return;}
    std::uintptr_t hero=0,root=0;bool beforeDown=false;
    if(!Scene(hero,root)||actor==hero||!Slot(actor,0x15C,0x23E1C0)||!Down(actor,beforeDown)){original(object);return;}
    const unsigned ref=reinterpret_cast<Ref>(GameAddress::At(exe,0xE5BC0))(object),now=GetTickCount();
    if(!ref||Lookup(ref)!=actor){original(object);return;}
    auto* lease=Find(actor,ref,root,now);if(!lease){original(object);return;}lease->tick=now;
    unsigned drag=0;unsigned char shield=0;const bool reserved=!Read(actor+0x91C,drag)||drag||
        !Read(actor+0x9D9,shield)||(shield&4)||BodyGrab::IsBodyHeld(hero,ref,now);
    ElevatorTransport::Carrier carrier{};float point[3]{};
    bool carried=!reserved&&ElevatorTransport::Actor(actor,reader,Lookup,carrier)&&ElevatorTransport::World(actor,reader,point);
    if(!carried&&!reserved&&lease->carrier.ref&&(lease->down||lease->recovering)&&
       ElevatorTransport::FromRef(lease->carrier.ref,reader,Lookup,carrier)&&carrier.object==lease->carrier.object&&
       ElevatorTransport::World(actor,reader,point)&&Within(carrier,point))carried=true;
    if(!carried){*lease={};original(object);return;}
    if(lease->carrier.ref!=carrier.ref||lease->carrier.object!=carrier.object){
        // Do not invent a standing floor from a body already in free flight.
        if(beforeDown){*lease={};original(object);return;}
        lease->carrier=carrier;lease->clearance=point[1]-carrier.position[1];++observed;
    }
    lease->down=lease->down||beforeDown;
    original(object);
    std::uintptr_t afterHero=0,afterScene=0;bool afterDown=false;
    if(!Scene(afterHero,afterScene)||afterHero!=hero||afterScene!=root||Lookup(ref)!=actor||!Down(actor,afterDown)){*lease={};return;}
    if(!beforeDown&&!afterDown&&!lease->down&&!lease->recovering){
        if(ElevatorTransport::World(actor,reader,point))lease->clearance=point[1]-carrier.position[1];return;
    }
    if(beforeDown&&!afterDown){lease->recovering=true;lease->until=now+8000;++recoveries;}
    if(lease->down&&!afterDown&&!lease->recovering){lease->recovering=true;lease->until=now+8000;++recoveries;}
    lease->down=afterDown;
    if(afterDown){lease->recovering=false;return;}
    if(!lease->recovering)return;
    if(std::int32_t(now-lease->until)>=0){lease->recovering=false;return;}
    if(!ElevatorTransport::FromRef(carrier.ref,reader,Lookup,carrier)||carrier.object!=lease->carrier.object||
       !ElevatorTransport::World(actor,reader,point)||!Within(carrier,point)){*lease={};return;}
    const float target=carrier.position[1]+lease->clearance,delta=target-point[1];
    if(!std::isfinite(delta)||std::fabs(delta)>2.f*scale){++rejected;*lease={};return;}
    if(std::fabs(delta)<.001f*scale)return; // Native transport already did the job.
    std::uintptr_t navigator=0;float basis[9]{},world[3]{};
    if(!Read(actor+0x3F4,navigator)||!Slot(navigator,0x1C,0x186AD0)){++rejected;return;}
    using GetRoot=void(__thiscall*)(void*,float*,float*);
    reinterpret_cast<GetRoot>(GameAddress::At(exe,0xE6990))(object,basis,world);
    point[1]=target;
    // Same navigator entry used by native elevator recovery at 6484EC. Move
    // both navigation and world geometry; never leave a mesh-only correction.
    reinterpret_cast<Nav>(GameAddress::At(exe,0x186AD0))(reinterpret_cast<void*>(navigator),point);
    if(Lookup(ref)==actor){reinterpret_cast<Root>(GameAddress::At(exe,0xE69A0))(object,basis,point);++corrections;}
}
bool Prefix(unsigned rva,const char* text){for(unsigned i=0;text[i*2];++i){unsigned char b=0;
    const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    if(!Read(GameAddress::At(exe,rva)+i,b)||unsigned(b)!=GameSignature::Byte(rva+i,(digit(text[i*2])<<4)|digit(text[i*2+1])))return false;}return true;}
}
Stats Snapshot(){return {observed.load(),recoveries.load(),corrections.load(),rejected.load()};}
bool Enabled(){return exe!=0;}
void UpdateActor(void* actor,ActorUpdate original){if(exe)Process(actor,original);else original(actor);}
bool Initialize(std::uintptr_t executable,float units){
    if(exe)return exe==executable;exe=executable;scale=units;
    if(!std::isfinite(scale)||scale<10||scale>1000||!Prefix(0x23E1C0,"81ec4c01000055568bf18a96d9090000")||
       !Prefix(0x186AD0,"53558be9d9451c8b4c240c")||!Prefix(0xE6990,"8b4904e9a8cbf4ff")||!Prefix(0xE69A0,"8b4904e998d1f4ff")){exe=0;return false;}
    return true;
}
}
