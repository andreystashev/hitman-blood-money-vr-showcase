#include "../../src/runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include "npc_loot.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include <atomic>
static_assert(sizeof(void*)==4,"NPC loot uses the native x86 ABI");
namespace NpcLoot { namespace {
using ResolveFn=std::uintptr_t(__cdecl*)(unsigned);
using RefFn=unsigned(__thiscall*)(void*);
using FindFn=std::uintptr_t(__thiscall*)(void*,const char*);
using StateFn=bool(__thiscall*)(void*,int,void*);
using OwnerFn=void(__thiscall*)(void*,unsigned,void*,bool,bool);
using RootFn=void(__thiscall*)(void*,const float*,const float*);
using DropFn=void(__thiscall*)(void*,void*,bool,bool);
using ObjectFn=std::uintptr_t(__thiscall*)(void*);
std::uintptr_t executable=0;bool enabled=false;float scale=100;
ResolveFn resolve=nullptr;RefFn reference=nullptr;FindFn find=nullptr;RootFn root=nullptr;DropFn drop=nullptr;
std::uintptr_t scene=0,hero=0;std::uint64_t generation=0;DWORD nextScan=0;
struct Pending {std::uintptr_t actor=0;unsigned ref=0;DWORD since=0,probeAt=0;} pending[512]{};
unsigned scanCursor=0;
std::atomic<unsigned> actorVisits{0},inventoryProbes{0},spills{0},itemsReleased{0},emptySkips{0},lastActors{0},lastSpills{0};
std::wstring logPath;
template<class T>bool Read(std::uintptr_t at,T& out){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&n)&&n==sizeof(out);}
bool Slot(std::uintptr_t object,unsigned offset,unsigned rva){std::uintptr_t table=0,fn=0;return Read(object,table)&&table&&Read(table+offset,fn)&&fn==GameAddress::At(executable,rva);}
bool Prefix(unsigned rva,const char* hex){for(unsigned i=0;hex[i*2];++i){auto d=[](char c){return c<='9'?c-'0':c-'a'+10;};unsigned char c=0;if(!Read(GameAddress::At(executable,rva)+i,c)||unsigned(c)!=GameSignature::Byte(rva+i,(d(hex[i*2])<<4)|d(hex[i*2+1])))return false;}return true;}
std::uintptr_t Method(std::uintptr_t object,unsigned slot){std::uintptr_t table=0,fn=0;return Read(object,table)&&Read(table+slot,fn)?fn:0;}
bool Actor(std::uintptr_t actor){unsigned char state=1,flags=0,special=0;
    return Slot(actor,0x560,0x104A30)&&Slot(actor,0x6AC,0x232330)&&Slot(actor,0x4B4,0x11E7A0)&&
        Read(actor+0x5E2,state)&&(state==0||state==2)&&Read(actor+0xA3C,flags)&&(flags&0x10)&&
        Read(actor+0xA3D,special)&&!(special&0x20);
}
bool Current(std::uintptr_t data,std::uintptr_t player,std::uintptr_t expectedScene){std::uintptr_t liveData=0,live=0,sys=0,engine=0,world=0;
    return Read(GameAddress::At(executable,0x42083C),liveData)&&liveData==data&&Read(data+0xA40,live)&&live==player&&
        Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0x90,world)&&world==expectedScene;
}
// Native CInventory +50 REFTAB32. Snapshot before SetItemOwner sends the old
// owner's RemoveItem message (5C5780 also deletes that item's take action).
bool Items(std::uintptr_t inventory,unsigned (&refs)[256],unsigned& count){
    count=0;std::uintptr_t block=0,tail=0;int per=0,words=0,blockWords=0,total=0;
    if(!Read(inventory+0x54,block)||!Read(inventory+0x58,tail)||!Read(inventory+0x5C,per)||
       !Read(inventory+0x60,blockWords)||!Read(inventory+0x64,total)||!Read(inventory+0x68,words)||
       per<1||per>4096||words!=1||blockWords!=per||total<0||total>256)return false;
    if(!total)return !block&&!tail;
    std::uintptr_t visited[128]{};unsigned visits=0;
    while(block&&count<static_cast<unsigned>(total)){
        if(visits==128)return false;for(unsigned i=0;i<visits;++i)if(visited[i]==block)return false;visited[visits++]=block;
        int used=0;std::uintptr_t next=0;
        if(!Read(block+8,used)||used<1||used>blockWords||count+used>static_cast<unsigned>(total)||!Read(block+4,next))return false;
        for(int i=0;i<used;++i)if(!Read(block+0x10+i*4,refs[count++]))return false;
        if(count==static_cast<unsigned>(total))return !next&&block==tail;
        block=next;
    }
    return false;
}
bool Position(std::uintptr_t object,float (&point)[3]){
    std::uintptr_t geom=0,visited[32]{};unsigned count=0;std::memset(point,0,sizeof(point));
    if(!Read(object+4,geom)||!geom)return false;
    while(geom){if(count==32)return false;for(unsigned i=0;i<count;++i)if(visited[i]==geom)return false;visited[count++]=geom;
        float matrix[9]{},pos[3]{},next[3]{};std::uintptr_t parent=0;
        if(!Read(geom,matrix)||!Read(geom+0x24,pos)||!Read(geom+0x50,parent))return false;
        for(unsigned a=0;a<3;++a){next[a]=point[0]*matrix[6+a]+point[1]*matrix[3+a]+point[2]*matrix[a]+pos[a];if(!std::isfinite(next[a]))return false;}
        std::memcpy(point,next,sizeof(next));geom=parent;
    }return true;
}
struct Item {std::uintptr_t object=0;unsigned ref=0;StateFn state=nullptr;OwnerFn owner=nullptr;};
bool Inspect(unsigned ref,unsigned actorRef,Item& out){
    const auto object=resolve(ref);unsigned owner=0,state=0,templ=0;std::uintptr_t geometry=0;
    if(!ref||!object||!Read(object+0x58,owner)||owner!=actorRef||!Read(object+0x4C,state)||(state!=1&&state!=2)||
       !Read(object+4,geometry)||!geometry||!Slot(object,0x27C,0x1113E0)||!Slot(object,0x250,0x111210)||
       !Read(object+0x50,templ)||!templ)return false;
    auto stateFn=Method(object,0x25C);
    if(stateFn!=GameAddress::At(executable,0x114000)&&stateFn!=GameAddress::At(executable,0x114C70)&&stateFn!=GameAddress::At(executable,0x24AAD0))return false;
    const auto t=resolve(templ);const auto pickup=t?Method(t,0x27C):0;
    // Template GetItemHands, the same filter used by CreateTakeActions at5C5955.
    // NPC inventory entries remain state1 (observed on dead guard REF224,
    // gun REF2273). Ownership/list membership, not state2, distinguishes loot
    // from an already dropped world item. Hand slots are checked in Spill.
    if(!pickup||pickup<GameAddress::At(executable,0x1000)||pickup>=GameAddress::At(executable,0x352000)||!reinterpret_cast<ObjectFn>(pickup)(reinterpret_cast<void*>(t)))return false;
    if(resolve(ref)!=object)return false;
    out={object,ref,reinterpret_cast<StateFn>(stateFn),reinterpret_cast<OwnerFn>(Method(object,0x27C))};return true;
}
void Log(unsigned actor,unsigned ref,const char* result){if(logPath.empty())return;FILE* f=RuntimePaths::OpenLog(logPath);if(f){std::fprintf(f,"tick=%lu actor=%u item=%u result=%s\n",GetTickCount(),actor,ref,result);std::fclose(f);}}
// A cheap native ownership/count probe avoids taking a complete inventory and
// rebuilding a world root forever after a body has already lost its loot.
// Re-query the component, not a persistent raw inventory pointer: revival,
// scripts and save loads may replace it or add another original item later.
bool HasLoot(std::uintptr_t actor,unsigned actorRef){
    ++inventoryProbes;const auto inventory=find(reinterpret_cast<void*>(actor),"Inventory");
    std::uintptr_t owner=0;int count=0;
    if(inventory){if(!Slot(inventory,0xA0,0x1C5880)||!Read(inventory+0x24,owner)||owner!=actor||
        !Read(inventory+0x64,count)||count<0||count>256)return false;
        if(count)return true;}
    unsigned weapon=0,weaponOwner=0;
    if(!Read(actor+0x908,weapon)||!weapon)return false;
    const auto object=resolve(weapon);
    return object&&Read(object+0x58,weaponOwner)&&weaponOwner==actorRef;
}
void Spill(std::uintptr_t data,std::uintptr_t actor,unsigned actorRef,std::uintptr_t world,unsigned maximum=256){
    ++spills;
    if(!Actor(actor)||resolve(actorRef)!=actor)return;
    const auto inventory=find(reinterpret_cast<void*>(actor),"Inventory");std::uintptr_t owner=0;
    unsigned refs[256]{},count=0;
    if(inventory&&(!Slot(inventory,0xA0,0x1C5880)||!Read(inventory+0x24,owner)||owner!=actor||!Items(inventory,refs,count)))return;
    // The actor's lazy-created personal firearm is not necessarily a CInventory
    // entry. Native death/knockout has already materialized it at639D00.
    unsigned weapon=0;if(Read(actor+0x908,weapon)&&weapon&&count<256){bool seen=false;for(unsigned i=0;i<count;++i)seen|=refs[i]==weapon;if(!seen)refs[count++]=weapon;}
    float point[3]{};if(!Position(actor,point))return;
    const float basis[9]{0,0,1,0,1,0,1,0,0};unsigned released=0;
    for(unsigned i=0;i<count&&released<maximum;++i){
        if(!Current(data,hero,world)||resolve(actorRef)!=actor||!Actor(actor))return;
        Item item{};if(!Inspect(refs[i],actorRef,item))continue;
        // Keep native hand-drop animations in charge until they detach the item.
        unsigned held[2]{};if(!Read(actor+0x328,held[0])||!Read(actor+0x3A8,held[1])||held[0]==item.ref||held[1]==item.ref)continue;
        const float angle=static_cast<float>(released%8)*.785398163f;
        float pos[3]{point[0]+std::cos(angle)*scale*.38f,point[1]+scale*.25f,point[2]+std::sin(angle)*scale*.38f};
        if(!Current(data,hero,world)||resolve(actorRef)!=actor||!Actor(actor))return;
        if(!item.state(reinterpret_cast<void*>(item.object),1,nullptr))continue;
        if(!Current(data,hero,world)||resolve(actorRef)!=actor||!Actor(actor))return;
        if(resolve(item.ref)!=item.object)continue;
        unsigned beforeOwner=0;if(!Read(item.object+0x58,beforeOwner)||beforeOwner!=actorRef)continue;
        // Native ownership change sends RemoveItem to the NPC, unregisters
        // body-menu actions, and reparents the original object into the scene.
        item.owner(reinterpret_cast<void*>(item.object),0,reinterpret_cast<void*>(world),true,true);
        if(!Current(data,hero,world)||resolve(actorRef)!=actor||!Actor(actor))return;
        if(resolve(item.ref)!=item.object)continue;
        unsigned after=0;if(!Read(item.object+0x58,after)||after){Log(actorRef,item.ref,"owner_changed");continue;}
        root(reinterpret_cast<void*>(item.object),basis,pos);
        // Now unowned: GetItemRootTM cannot traverse a stale body attachment.
        // Standard collision-aware drop creates its own QRigidBody and pickup.
        if(!Current(data,hero,world)||resolve(actorRef)!=actor||!Actor(actor)||resolve(item.ref)!=item.object)return;
        drop(reinterpret_cast<void*>(actor),reinterpret_cast<void*>(item.object),true,false);
        ++released;++itemsReleased;Log(actorRef,item.ref,"dropped");
    }
}
}
bool Initialize(std::uintptr_t exe,const wchar_t* ini,float units){
    executable=exe;enabled=false;
    if(!exe||!std::isfinite(units)||units<=0||!Prefix(0xE6FC0,"83ec08578bf9")||
       !Prefix(0x1113E0,"83ec08538b5c2410568bf1")||!Prefix(0x11E7A0,"b870c90000")||
       !Prefix(0x1C5780,"83ec0c538b5c2414"))return false;
    resolve=reinterpret_cast<ResolveFn>(GameAddress::At(exe,0xE5BE0));reference=reinterpret_cast<RefFn>(GameAddress::At(exe,0xE5BC0));
    find=reinterpret_cast<FindFn>(GameAddress::At(exe,0xE6FC0));root=reinterpret_cast<RootFn>(GameAddress::At(exe,0xE69A0));drop=reinterpret_cast<DropFn>(GameAddress::At(exe,0x11E7A0));
    scale=units;enabled=GetPrivateProfileIntW(L"Interaction",L"NpcLootDrop",1,ini)!=0;
    if(ini)logPath=RuntimePaths::TraceFromFile(ini,L"npc-loot.log");
    Log(0,0,enabled?"initialized_enabled":"initialized_disabled");
    return true;
}
void Tick(const InteractionGame::Context& context,bool active){
    lastActors=lastSpills=0;
    if(!enabled||!active||!context.supported||!context.gameplay||context.busy)return;
    std::uintptr_t data=0,sys=0,engine=0,world=0;
    if(!Read(GameAddress::At(executable,0x42083C),data)||!data||!Read(GameAddress::At(executable,0x420820),sys)||!sys||
       !Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||!Read(engine+0x90,world)||!world||!Current(data,context.player,world))return;
    if(world!=scene||hero!=context.player||generation!=context.generation){scene=world;hero=context.player;generation=context.generation;nextScan=0;scanCursor=0;for(auto& p:pending)p={};}
    const auto now=GetTickCount();if(nextScan&&static_cast<LONG>(now-nextScan)<0)return;nextScan=now+8;
    unsigned count=0;if(!Read(data+8,count)||count>512)return;
    unsigned performed=0;
    for(unsigned n=0;n<std::min(count,16u);++n){const auto i=scanCursor++%count;std::uintptr_t actor=0;unsigned char state=1;
        ++actorVisits;++lastActors;
        auto& p=pending[i];if(!Read(data+0xC+i*4,actor)||!actor||actor==hero||
            !Read(actor+0x5E2,state)||(state!=0&&state!=2)||!Actor(actor)){p={};continue;}
        const auto ref=reference(reinterpret_cast<void*>(actor));if(!ref||resolve(ref)!=actor){p={};continue;}
        if(p.actor!=actor||p.ref!=ref){p={actor,ref,now};continue;}
        if(now-p.since<750||(p.probeAt&&static_cast<LONG>(now-p.probeAt)<0))continue;
        // Empty native inventory/changed owner is the persistent deduplication
        // record. No pointer-based once-only flag survives a load or revival.
        if(!HasLoot(actor,ref)){++emptySkips;p.probeAt=now+500;continue;}
        if(performed)continue; // At most one native mutation chain per player tick.
        Spill(data,actor,ref,world,4);p.probeAt=now+250;++performed;++lastSpills;
        if(!Current(data,context.player,world))return;
    }
}
Stats Snapshot(){return {actorVisits.load(),inventoryProbes.load(),spills.load(),itemsReleased.load(),emptySkips.load(),lastActors.load(),lastSpills.load()};}
}
