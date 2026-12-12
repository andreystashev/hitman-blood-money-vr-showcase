#include "../../src/game_address.hpp"
#include "../../src/game_signature.hpp"
#include "native_body_disposal.hpp"
#include "body_grab.hpp"
#include "clothes_world.hpp"
#include "traversal_world.hpp"
#include "native_action_events.hpp"
#include "item_policy.hpp"
#include "../../src/camera_anchor.hpp"
#include "../../src/interaction_focus.hpp"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <initializer_list>
#include <cmath>
#if !defined(BODY_GRAB_TEST)
#include "MinHook.h"
#endif

namespace BodyDisposal { namespace {
std::uintptr_t executable=0;
std::atomic<bool> enabled{false};std::atomic<std::uintptr_t> currentPlayer{0};
std::atomic<bool> manualTraversal{false};
thread_local bool explicitUse=false,previewUse=false;
thread_local unsigned queriedType=0;
using ResolveFn=std::uintptr_t (__cdecl*)(std::uint32_t);
using ActionFn=std::uintptr_t (__thiscall*)(void*,unsigned);
using RangeFn=bool (__thiscall*)(void*,void*);
using StartFn=void (__thiscall*)(void*,int,std::uint32_t,void*);
using HideFn=void (__thiscall*)(void*);
using FindFn=std::uintptr_t (__thiscall*)(void*,const char*);
using RailFn=void (__thiscall*)(void*);
using CanActionFn=bool (__thiscall*)(void*,void*,bool,bool,bool);
ResolveFn resolve=nullptr;ActionFn actionFor=nullptr;StartFn start=nullptr;HideFn hide=nullptr;
FindFn componentFor=nullptr;
RailFn updateRail=nullptr;
CanActionFn originalCanAction=nullptr;
using RunActionFn=void(__thiscall*)(void*,std::uint32_t);
RunActionFn originalRunAction=nullptr;
using DraggedFn=bool (__cdecl*)(std::uintptr_t,std::uint32_t);
DraggedFn originalDragged=nullptr;
std::atomic<bool> crimeInstalled{false};
std::atomic<std::uint32_t> crimeCalls{0},crimeSignals{0},crimeRef{0},crimeNativeMatches{0};
std::atomic<std::uint32_t> nearbyCalls{0},nearbyOwners{0},eventLists{0},eventVisits{0},nativeLookups{0},discoveryFallbacks{0},usabilityChecks{0};
std::atomic<std::uint32_t> generatedLists{0},generatedEvents{0},generatedFailures{0};
template<class T> bool Read(std::uintptr_t at,T& out){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
    reinterpret_cast<void*>(at),&out,sizeof(out),&n)&&n==sizeof(out);}
template<class T> bool Write(std::uintptr_t at,const T& value){SIZE_T n=0;return at&&WriteProcessMemory(GetCurrentProcess(),
    reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
bool Entry(std::uintptr_t object,unsigned slot,std::uintptr_t rva){std::uintptr_t table=0,fn=0;
    return Read(object,table)&&table&&Read(table+slot,fn)&&fn==GameAddress::At(executable,rva);}
bool Prefix(unsigned rva,const unsigned char* prefix,std::size_t count){unsigned char actual[16]{};SIZE_T n=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(GameAddress::At(executable,rva)),actual,count,&n)&&
        n==count&&GameSignature::Match(rva,actual,prefix,count);}
bool __fastcall CanAction(void* player,void*,void* action,bool a,bool b,bool c){
    unsigned type=0;
    if(enabled.load()&&reinterpret_cast<std::uintptr_t>(player)==currentPlayer.load()&&
       Read(reinterpret_cast<std::uintptr_t>(action)+0x30,type)){
        if(type==9)return false;
        if(manualTraversal.load()&&(type==13||type==14||type==19||type==32)&&!explicitUse&&!previewUse)return false;
    }
    struct Query {unsigned old=queriedType;Query(unsigned type){queriedType=type;}~Query(){queriedType=old;}} query(type);
    return originalCanAction&&originalCanAction(player,action,a,b,c);
}
#if !defined(BODY_GRAB_TEST)
using SpaceFn=bool(__fastcall*)(void*,void*,const void*,const void*,const void*,const void*);
SpaceFn originalSpace=nullptr;
bool __fastcall ActionSpace(void* a,void* b,const void* c,const void* d,const void* e,const void* f){
    // Only CanDoAction's last desktop-facing box test. Its mission callback,
    // availability flags and idle checks still execute. Nearby has its own
    // controller distance/ray-to-bounds check, including long truck geometry.
    if((previewUse||explicitUse)&&queriedType==6&&
       reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))==GameAddress::At(executable,0x1FB22C))return true;
    return originalSpace(a,b,c,d,e,f);
}
#endif
void __fastcall RunAction(void* action,void*,std::uint32_t actor){
    unsigned type=0;
    if(enabled.load()&&manualTraversal.load()&&!explicitUse&&resolve&&resolve(actor)==currentPlayer.load()&&
       Read(reinterpret_cast<std::uintptr_t>(action)+0x30,type)&&(type==13||type==14||type==19||type==32))return;
    if(originalRunAction)originalRunAction(action,actor);
}
// 52B5E0 -> 5FA4A0 -> 5F2390 checks the dragged body REF at 3D4 and
// bit800 at 3D8. Expose them only during this synchronous, verified query;
// do not start native dragging or leave that state in the player update.
struct QueryBody {
    std::uintptr_t player;std::uint32_t ref=0,flags=0;bool valid=false;
    QueryBody(std::uintptr_t p,std::uint32_t body):player(p){
        if(!Read(p+0x3D4,ref)||!Read(p+0x3D8,flags)||(flags&0x800))return;
        if(!Write(p+0x3D4,body))return;
        if(!Write(p+0x3D8,flags|0x800u)){Write(p+0x3D4,ref);return;}
        valid=true;
    }
    ~QueryBody(){if(valid){Write(player+0x3D4,ref);Write(player+0x3D8,flags);}}
};
// Script VM native query 6A4110 resolves the exact body, reads actor+91C,
// obtains that owner's REF and compares it with gameData+A44 (the hero REF).
// Physical pins have no native drag owner. Add only the equivalent query
// result for an exact live grip, leaving physics, camera and all actor flags alone.
bool QueryDragged(std::uintptr_t context,std::uint32_t body,std::uint32_t now){
    ++crimeCalls;crimeRef=body;
    if(originalDragged(context,body)){++crimeNativeMatches;return true;}
    if(BodyGrab::IsBodyHeld(currentPlayer.load(),body,now)){++crimeSignals;return true;}
    return false;
}
#if !defined(BODY_GRAB_TEST)
bool __cdecl DraggedHook(std::uintptr_t context,std::uint32_t body){
    return QueryDragged(context,body,GetTickCount());
}
#endif
struct Destination {std::uint32_t ownerRef=0;std::uintptr_t owner=0,action=0;int kind=0;std::uintptr_t rail=0;};
bool IdlePlayer(std::uintptr_t player){std::uintptr_t data=0,live=0,manager=0,action=0;unsigned id=0;
    return executable&&enabled.load()&&currentPlayer.load()==player&&
        Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,live)&&live==player&&
        Entry(player,0x3CC,0x1FA4A0)&&Read(player+0x17C,manager)&&manager&&Read(manager+4,action)&&
        (!action||(Read(action+4,id)&&!id));}
bool NearbyRefs(std::uintptr_t player,std::uint32_t (&refs)[4096],unsigned& count){
    std::uintptr_t table=0,block=0,tail=0;int per=0,words=0,blockWords=0,total=0;
    if(!Read(player+0x3C8,table)||!table||!Read(table+4,block)||!Read(table+8,tail)||
       !Read(table+0xC,per)||!Read(table+0x10,blockWords)||!Read(table+0x14,total)||!Read(table+0x18,words)||
       per<1||per>4096||words<1||words>16||blockWords!=per*words||total<1||total>4096)return false;
    unsigned visits=0;std::uintptr_t visited[128]{};
    while(block&&count<static_cast<unsigned>(total)){
        if(visits==128)return false;for(unsigned v=0;v<visits;++v)if(visited[v]==block)return false;visited[visits++]=block;
        int used=0;std::uintptr_t next=0;
        if(!Read(block+8,used)||used<1||used>blockWords||used%words||count+used/words>static_cast<unsigned>(total)||!Read(block+4,next))return false;
        for(int i=0;i<used/words;++i)if(!Read(block+0x10+i*words*4,refs[count++]))return false;
        if(count==static_cast<unsigned>(total)){if(next||block!=tail)return false;break;}block=next;
    }
    if(count!=static_cast<unsigned>(total))return false;
    return true;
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
        for(float value:next)if(!std::isfinite(value))return false;
        std::memcpy(point,next,sizeof(next));geometry=parent;
    }
    return true;
}
Destination lastDestination{};std::uintptr_t destinationPlayer=0;std::uint32_t destinationBody=0;
bool GroundClothes(std::uintptr_t owner){std::uintptr_t table=0;return Read(owner,table)&&table==GameAddress::At(executable,0x3886B4);}
bool GroundClothesAllowed(std::uintptr_t player,std::uintptr_t owner){
    std::uintptr_t worn=0;float from[3]{},to[3]{};
    if(!Read(player+0xFD0,worn)||!worn||!WorldPosition(player,from)||!WorldPosition(owner,to))return false;
    float distance=0;for(unsigned a=0;a<3;++a)distance+=(from[a]-to[a])*(from[a]-to[a]);
    if(!std::isfinite(distance)||distance>250.f*250.f)return false;
    // Native CanTakeClothes preserves outfit identity, state and mission rules.
    // Screen-facing InRange belongs to the desktop selection camera; VR uses
    // the independently validated hand/HMD ray and range instead.
    using CanTakeFn=bool(__thiscall*)(void*,void*);
    return reinterpret_cast<CanTakeFn>(GameAddress::At(executable,0x1F6610))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(owner));
}
unsigned MappedCommand(std::uintptr_t player,unsigned type,std::uintptr_t action){
    std::uintptr_t table=0;if(!Read(player+0x81C,table)||table!=GameAddress::At(executable,0x390E5C))return 0;
    using Map=unsigned(__thiscall*)(void*,unsigned,void*,bool);
    return reinterpret_cast<Map>(GameAddress::At(executable,0x2172F0))(reinterpret_cast<void*>(player+0x81C),type,reinterpret_cast<void*>(action),false);
}
bool UsableEvent(std::uintptr_t player,std::uintptr_t owner,unsigned type,std::uintptr_t action){
    ++usabilityChecks;
    if(!actionFor||!owner||!Entry(owner,0x100,0xE6FC0))return false;
    unsigned actual=0,flags=0;std::uintptr_t actualOwner=0;
    if(type==36){unsigned left=0,right=0;Read(player+0x328,left);Read(player+0x3A8,right);
        if(!left&&!right)return false;
        if(StorageAvailable(player,action,0)||StorageAvailable(player,action,1))return true;
        if(!right)return false;
    }
    struct Preview {bool old=previewUse;Preview(){previewUse=true;}~Preview(){previewUse=old;}} preview;
    return action&&Entry(action,0x90,0x12B5E0)&&Entry(action,0x98,0x12B890)&&
        Read(action+0x30,actual)&&actual==type&&Read(action+0x24,actualOwner)&&actualOwner==owner&&
        Read(action+0x48,flags)&&!(flags&5)&&(type==4&&GroundClothes(owner)?GroundClothesAllowed(player,owner):
        reinterpret_cast<RangeFn>(GameAddress::At(executable,0x12B5E0))(reinterpret_cast<void*>(action),reinterpret_cast<void*>(player)));
}
std::uintptr_t FirstAction(std::uintptr_t owner,unsigned type){
    ++nativeLookups;return actionFor(reinterpret_cast<void*>(owner),type);
}
struct OwnerEvents {
    struct Event {std::uintptr_t action;unsigned type;};
    Event entries[256]{};unsigned count=0;std::uint64_t types=0;bool complete=false;
};
OwnerEvents ReadOwnerEvents(std::uintptr_t owner){
    OwnerEvents events{};bool overflow=false,knownArray=false;++eventLists;
    events.complete=NativeActionEvents::Each(executable,owner,[](auto at,auto& value){return Read(at,value);},[&](std::uintptr_t action){
        ++eventVisits;unsigned type=0;std::uintptr_t actualOwner=0;
        if(!Entry(action,0x90,0x12B5E0)||!Entry(action,0x98,0x12B890)||!Read(action+0x30,type)||
           !Read(action+0x24,actualOwner)||actualOwner!=owner)return;
        if(type<2||type>42)return;
        if(events.count==256){overflow=true;return;}
        events.entries[events.count++]={action,type};events.types|=std::uint64_t(1)<<type;
    })&&!overflow;
    // A derived provider can override its range/run methods while returning
    // ordinary generated actions. Inspect the same first "Action" provider
    // used by native GetAction, rather than treating those events as absent.
    if(events.complete&&componentFor){
        const auto provider=componentFor(reinterpret_cast<void*>(owner),"Action");unsigned char generated=0;
        if(provider&&(!Entry(provider,0x94,0x12B980)||!Read(provider+0x52,generated)))events.complete=false;
        else if(provider&&generated){
            // +52 is set on ordinary native NPC actions too. FindAction reads
            // the initialized array returned by 52B670: +F4 points to a count
            // followed by inline action pointers, often the provider's +70.
            // Its types, rather than just packed events, drive GetAction.
            // Keep packed entries separately for the existing duplicate-event
            // precedence. Native GetAction still chooses the first per type.
            ++generatedLists;std::uintptr_t array=0;unsigned count=0;std::uint64_t types=0;
            bool valid=Read(provider+0xF4,array)&&array&&Read(array,count)&&count<=256;
            for(unsigned i=0;valid&&i<count;++i){std::uintptr_t action=0;unsigned type=0;
                valid=Read(array+4+i*4,action)&&action&&Read(action+0x30,type);
                if(valid){++generatedEvents;if(type>=2&&type<=42)types|=std::uint64_t(1)<<type;}
            }
            if(valid){events.types=types;knownArray=true;}
            else{events.complete=false;++generatedFailures;}
        }
    }
    // -1 is the native FindAction wildcard, not a guessed action id. Check
    // it once for an empty list rather than suppressing an opaque provider.
    if(events.complete&&!events.count&&!knownArray&&FirstAction(owner,~0u))events.complete=false;
    if(!events.complete)++discoveryFallbacks;
    return events;
}
template<class Visit> void OwnerActions(std::uintptr_t owner,unsigned type,Visit visit){
    if(!actionFor||!owner||!Entry(owner,0x100,0xE6FC0))return;
    const auto first=FirstAction(owner,type);
    if(!first)return; // No event of this type: do not rescan the owner's list.
    visit(first);
    NativeActionEvents::Each(executable,owner,[](auto at,auto& value){return Read(at,value);},[&](std::uintptr_t action){
        unsigned actual=~0u;std::uintptr_t actualOwner=0;
        if(action!=first&&Entry(action,0x90,0x12B5E0)&&Entry(action,0x98,0x12B890)&&
           Read(action+0x30,actual)&&actual==type&&Read(action+0x24,actualOwner)&&actualOwner==owner)visit(action);
    });
}
template<class Visit> void NearbyOwnerActions(std::uintptr_t owner,unsigned type,const OwnerEvents& events,Visit visit){
    if(!events.complete){OwnerActions(owner,type,visit);return;}
    if(!(events.types&(std::uint64_t(1)<<type)))return;
    // Preserve GetAction's first-event precedence and the packed list's order
    // within a type. Only discovery is shared, never the current permissions.
    const auto first=FirstAction(owner,type);if(!first)return;
    visit(first);
    for(unsigned i=0;i<events.count;++i)if(events.entries[i].type==type&&events.entries[i].action!=first)visit(events.entries[i].action);
}
bool UsableAction(std::uintptr_t player,std::uintptr_t owner,unsigned type){
    bool result=false;OwnerActions(owner,type,[&](auto action){if(!result)result=UsableEvent(player,owner,type,action);});return result;
}
void Consider(std::uintptr_t owner,std::uint32_t ref,const float hand[3],float radius,const float* direction,Target next,Target& out){
            std::uintptr_t geometry=0;float center[3]{},extents[3]{},basis[9]{},origin[3]{};
            bool bounds=Read(owner+4,geometry)&&geometry&&Read(geometry+0x30,center)&&Read(geometry+0x40,extents)&&
                ReadActorWorldRoot(owner,[](auto at,auto& v){return Read(at,v);},basis,origin,false);
            float total=0;for(unsigned a=0;a<3;++a){bounds=bounds&&std::isfinite(center[a])&&std::isfinite(extents[a])&&extents[a]>=0&&extents[a]<=10000;total+=extents[a];}
            if(bounds&&total>.001f){
                std::memcpy(next.position,origin,sizeof(origin));
                for(unsigned c=0;c<3;++c){const auto* axis=basis+(2-c)*3;float local=0;
                    for(unsigned a=0;a<3;++a)local+=(hand[a]-origin[a])*axis[a];
                    local=std::fmax(center[c]-extents[c],std::fmin(center[c]+extents[c],local));
                    for(unsigned a=0;a<3;++a)next.position[a]+=local*axis[a];}
                next.height=0;
                float nearDistance=0;for(unsigned a=0;a<3;++a)nearDistance+=(hand[a]-next.position[a])*(hand[a]-next.position[a]);
                float contact[3]{};
                if(direction&&nearDistance>25.f*25.f&&InteractionFocus::RayBox(hand,direction,basis,origin,center,extents,radius,contact))
                    std::memcpy(next.position,contact,sizeof(contact));
            }
            float distance=0;for(unsigned a=0;a<3;++a){const float d=hand[a]-next.position[a];distance+=d*d;}
            if(distance>radius*radius)return;
            struct Vec {float x,y,z;};
            const Vec from{hand[0]/100,hand[1]/100,hand[2]/100},to{next.position[0]/100,next.position[1]/100,next.position[2]/100};
            const Vec forward=direction?Vec{direction[0],direction[1],direction[2]}:Vec{};
            const float score=InteractionFocus::Score(from,forward,to,radius/100,direction!=nullptr);
            if(score>=0&&score<out.score){out=next;out.ref=ref;out.score=score;}
}
bool Lid(std::uintptr_t owner,std::uintptr_t& component,unsigned& state){
    if(!componentFor)return false;
    component=componentFor(reinterpret_cast<void*>(owner),"BodyContainer");
    std::uintptr_t table=0,actualOwner=0;
    if(!component||!Read(component,table)||table!=GameAddress::At(executable,0x38A714)||
       !Read(component+0x24,actualOwner)||actualOwner!=owner||!Read(component+0x38,state)||state>1)return false;
    const auto action=FirstAction(owner,30);unsigned type=0,flags=0;
    return action&&Entry(action,0x90,0x12B5E0)&&Read(action+0x24,actualOwner)&&actualOwner==owner&&
        Read(action+0x30,type)&&type==30&&Read(action+0x48,flags)&&!(flags&4);
}
bool DoorInfo(std::uintptr_t owner,unsigned char (&info)[0x30]){
    // RequestDoorInfo fills the native 0x30-byte descriptor (5BA38A).
    // OperateDoor itself is deliberately a no-op at 5BA36F -> 5BA60B.
    // HMControl converts it to OpenDoor / CloseDoor, carrying the actor REF.
    unsigned message=0,state=~0u;std::memset(info,0,sizeof(info));
    std::memcpy(info,&state,4);
    if(!Entry(owner,0x120,0xE7770)||!Read(GameAddress::At(executable,0x5AE07C),message)||!message||message>0xffff)return false;
    using MessageFn=unsigned(__thiscall*)(void*,unsigned,void*,void*);
    reinterpret_cast<MessageFn>(GameAddress::At(executable,0xE7770))(reinterpret_cast<void*>(owner),message,info,nullptr);
    std::memcpy(&state,info,4);return state<=5;
}
bool DoorClosingAction(std::uintptr_t owner,bool& close){
    unsigned char info[0x30]{};unsigned state=0;if(!DoorInfo(owner,info))return false;
    std::memcpy(&state,info,4);close=state==0||state==2||state==4;return true;
}
bool FindContainer(std::uintptr_t player,std::uint32_t bodyRef,Destination& found){
    if(!IdlePlayer(player)||!bodyRef||!resolve(bodyRef))return false;
    std::uint32_t refs[4096]{};unsigned count=0;if(!NearbyRefs(player,refs,count))return false;
    QueryBody query(player,bodyRef);if(!query.valid)return false;
    for(unsigned i=0;i<count;++i){
        const auto owner=resolve(refs[i]);if(!owner||!Entry(owner,0x100,0xE6FC0))continue;
        for(unsigned requested:{30u,23u}){
        const auto action=FirstAction(owner,requested);unsigned type=0,flags=0;std::uintptr_t actualOwner=0;
        if(!action||!Entry(action,0x90,0x12B5E0)||!Entry(action,0x98,0x12B890)||
           !Read(action+0x30,type)||type!=requested||!Read(action+0x48,flags)||(flags&5)||
           !Read(action+0x24,actualOwner)||actualOwner!=owner)continue;
        int kind=7;
        if(type==30){
            const auto component=componentFor(reinterpret_cast<void*>(owner),"BodyContainer");
            std::uintptr_t vtable=0,componentOwner=0;unsigned occupied=0,state=0,subtype=0;
            // Native HMControl 6170ED..617130: reject a full/closed/closing
            // container; subtype1 -> DisposeBody(2), subtype0 -> (3), subtype2 -> (6).
            if(!component||!Read(component,vtable)||vtable!=GameAddress::At(executable,0x38A714)||
               !Read(component+0x24,componentOwner)||componentOwner!=owner||
               !Read(component+0x44,occupied)||occupied||!Read(component+0x38,state)||state==1||state==3||state>3||
               !Read(component+0x3C,subtype)||subtype>2)continue;
            kind=subtype==0?3:subtype==1?2:6;
        }
        if(reinterpret_cast<RangeFn>(GameAddress::At(executable,0x12B5E0))(reinterpret_cast<void*>(action),reinterpret_cast<void*>(player))){
            found={refs[i],owner,action,kind};return true;
        }
        }
    }
    return false;
}
bool Find(std::uintptr_t player,std::uint32_t bodyRef,Destination& found){
    if(FindContainer(player,bodyRef,found))return true;
    if(!IdlePlayer(player)||!bodyRef||!resolve(bodyRef))return false;
    QueryBody query(player,bodyRef);if(!query.valid)return false;
    // HMControl 617139 scans native rail geometry (5F1F40); action58 then
    // starts DropDeadBody(4,bodyRef,nullptr), not the chute/container action.
    updateRail(reinterpret_cast<void*>(player));std::uintptr_t rail=0;unsigned blocked=0;
    if(!Read(player+0x138C,rail)||!rail||!Entry(rail,0x100,0xE6FC0)||
       !Read(player+0x1050,blocked)||blocked)return false;
    found={0,0,0,4,rail};return true;
}
}
bool Initialize(std::uintptr_t base){
    if(executable)return executable==base;executable=base;
    constexpr unsigned char can[]={0x81,0xec,0x18,1,0,0,0x53,0x8b,0x9c,0x24,0x20,1,0,0};
    constexpr unsigned char begin[]={0x53,0x8b,0x5c,0x24,0x0c,0x85,0xdb,0x56,0x8b,0xf1};
    constexpr unsigned char hidden[]={0x83,0x49,0x48,1,0xc3};
    constexpr unsigned char range[]={0x57,0x8b,0xf9,0xf6,0x47,0x48,5,0x74,6};
    constexpr unsigned char getter[]={0x8b,1,0x68,0xe0,0x27,0x77,0,0xff,0x90,0,1,0,0};
    constexpr unsigned char rail[]={0x81,0xec,0xa4,0,0,0,0x53,0x56,0x8b,0xf1};
    constexpr unsigned char dragged[]={0x8b,0x44,0x24,8,0x50,0xe8,0xc6,0x1a,0xe4,0xff,0x83,0xc4,4};
    constexpr unsigned char run[]={0x53,0x56,0x57,0x8b,0x7c,0x24,0x10,0x57,0x8b,0xf1};
    constexpr unsigned char door[]={0x8b,0x44,0x24,8,0x8b,0x4c,0x24,4,0x8b,0x11,0x89,0x44,0x24,8};
    constexpr unsigned char command[]={0x53,0x8b,0x5c,0x24,8,0x56,0x57,0x8b,0x7c,0x24,0x14,0x8b,0xf1,0x8b,6};
    constexpr unsigned char lidMessage[]={0xA1,0x80,0xEF,0x9A,0,0x85,0xC0,0x75,1,0xCC};
    constexpr unsigned char canClothes[]={0x83,0xec,0x0c,0x56,0x57,0x8b,0xf9,0x8b,0x87,0xd0,0x0f,0,0};
    constexpr unsigned char pickupClothes[]={0x56,0x8b,0xf1,0x8b,6,0xff,0x90,0x94,3,0,0};
    constexpr unsigned char mapper[]={0x8b,0x44,0x24,4,0x83,0xec,8,0x83,0xf8,0x2a,0x57};
    constexpr unsigned char dispatch[]={0x53,0x56,0x8b,0xf1,0x8b,0x46,0x0c,0x8d,0x48,0xfe};
    if(!base||!Prefix(0x2172F0,mapper,sizeof(mapper))||!Prefix(0x216280,dispatch,sizeof(dispatch))||!Prefix(0x1FA4A0,can,sizeof(can))||!Prefix(0x201C90,begin,sizeof(begin))||
       !Prefix(0x12B070,hidden,sizeof(hidden))||!Prefix(0x12B5E0,range,sizeof(range))||!Prefix(0x10EF60,getter,sizeof(getter))||
       !Prefix(0x1F1F40,rail,sizeof(rail))||!Prefix(0x2A4110,dragged,sizeof(dragged))||!Prefix(0x12B890,run,sizeof(run))||
       !Prefix(0x1C1820,door,sizeof(door))||!Prefix(0x1C1850,door,sizeof(door))||!Prefix(0xE7770,command,sizeof(command))||
       !Prefix(0x1C78F0,lidMessage,sizeof(lidMessage))||!Prefix(0x1F6610,canClothes,sizeof(canClothes))||!Prefix(0x201AA0,pickupClothes,sizeof(pickupClothes))){executable=0;return false;}
#if !defined(BODY_GRAB_TEST)
    auto target=reinterpret_cast<void*>(GameAddress::At(base,0x1FA4A0));
    auto draggedTarget=reinterpret_cast<void*>(GameAddress::At(base,0x2A4110));
    auto runTarget=reinterpret_cast<void*>(GameAddress::At(base,0x12B890));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&CanAction),reinterpret_cast<void**>(&originalCanAction))!=MH_OK){executable=0;return false;}
    if(MH_CreateHook(draggedTarget,reinterpret_cast<void*>(&DraggedHook),reinterpret_cast<void**>(&originalDragged))!=MH_OK){MH_RemoveHook(target);executable=0;return false;}
    if(MH_CreateHook(runTarget,reinterpret_cast<void*>(&RunAction),reinterpret_cast<void**>(&originalRunAction))!=MH_OK){MH_RemoveHook(target);MH_RemoveHook(draggedTarget);executable=0;return false;}
    if(MH_EnableHook(target)!=MH_OK||MH_EnableHook(draggedTarget)!=MH_OK||MH_EnableHook(runTarget)!=MH_OK){
        MH_DisableHook(target);MH_DisableHook(draggedTarget);MH_DisableHook(runTarget);MH_RemoveHook(target);MH_RemoveHook(draggedTarget);MH_RemoveHook(runTarget);executable=0;return false;}
    constexpr unsigned char space[]={0x83,0xec,0x54,0x53,0x56,0x57,0x8b,0x7c,0x24,0x68};
    auto spaceTarget=reinterpret_cast<void*>(GameAddress::At(base,0x37640));
    if(!Prefix(0x37640,space,sizeof(space))||
       MH_CreateHook(spaceTarget,reinterpret_cast<void*>(&ActionSpace),reinterpret_cast<void**>(&originalSpace))!=MH_OK||MH_EnableHook(spaceTarget)!=MH_OK){
        for(auto hook:{spaceTarget,target,draggedTarget,runTarget}){MH_DisableHook(hook);MH_RemoveHook(hook);}
        executable=0;return false;
    }
    crimeInstalled=true;
#endif
    resolve=reinterpret_cast<ResolveFn>(GameAddress::At(base,0xE5BE0));actionFor=reinterpret_cast<ActionFn>(GameAddress::At(base,0x10EF60));
    componentFor=reinterpret_cast<FindFn>(GameAddress::At(base,0xE6FC0));
    updateRail=reinterpret_cast<RailFn>(GameAddress::At(base,0x1F1F40));
    start=reinterpret_cast<StartFn>(GameAddress::At(base,0x201C90));hide=reinterpret_cast<HideFn>(GameAddress::At(base,0x12B070));return true;
}
bool SetMenuPreview(bool value){const bool old=previewUse;previewUse=value;return old;}
bool StorageAvailable(std::uintptr_t player,std::uintptr_t event,unsigned hand){
    if(hand>1||!IdlePlayer(player)||!componentFor||!event||!Entry(event,0x90,0x12B5E0))return false;
    unsigned pending=1;if(!Read(player+0x113C,pending)||pending)return false; // Native CanPutWeapon's active-item gate.
    constexpr unsigned char can[]={0xa1,0x3c,8,0x82,0,0x83,0xec,0x1c,0x56,0x8b,0xf1};
    if(!Prefix(0x257ED0,can,sizeof(can)))return false;
    unsigned type=0,flags=0,ref=0,ownerRef=0,templ=0;std::uintptr_t owner=0;int weaponType=0;
    if(!Read(event+0x30,type)||type!=36||!Read(event+0x48,flags)||(flags&5)||!Read(event+0x24,owner)||
       !owner||!Entry(owner,0x100,0xE6FC0)||!Read(player+(hand?0x3A8:0x328),ref)||!ref)return false;
    const auto item=resolve(ref);
    if(!item||!Read(item+0x58,ownerRef)||resolve(ownerRef)!=player||!Read(item+0x50,templ)||
       !Read(resolve(templ)+0x160,weaponType)||!ItemPolicy::Firearm(weaponType))return false;
    float from[3]{},to[3]{};if(!WorldPosition(player,from)||!WorldPosition(owner,to))return false;
    float distance=0;for(unsigned a=0;a<3;++a)distance+=(from[a]-to[a])*(from[a]-to[a]);
    if(!std::isfinite(distance)||distance>250.f*250.f)return false;
    const auto storage=componentFor(reinterpret_cast<void*>(owner),"ZHitmanWeaponStorage");std::uintptr_t actualOwner=0;
    if(!storage||!Read(storage+0x24,actualOwner)||actualOwner!=owner)return false;
    using Can=bool(__thiscall*)(void*,void*);
    return reinterpret_cast<Can>(GameAddress::At(executable,0x257ED0))(reinterpret_cast<void*>(storage),reinterpret_cast<void*>(item));
}
bool StoreWeapon(std::uintptr_t player,std::uintptr_t event,unsigned hand){
    if(!StorageAvailable(player,event,hand)||!Entry(player,0x390,0x1F4F30)||!Entry(player,0x37C,0x1EC330))return false;
    constexpr unsigned char create[]={0x6a,0xff,0x68,0x33,0x56,0x73,0};
    constexpr unsigned char queue[]={0x8b,0x44,0x24,4,0x85,0xc0,0x75,1,0xcc,0x8b,0x89,0x7c,1,0,0};
    constexpr unsigned char cleanup[]={0x83,0xec,0x10,0x53,0x56,0x8b,0xf1};
    if(!Prefix(0x1F4F30,create,sizeof(create))||!Prefix(0x1EC330,queue,sizeof(queue))||!Prefix(0x257D90,cleanup,sizeof(cleanup)))return false;
    unsigned ref=0;std::uintptr_t owner=0;if(!Read(player+(hand?0x3A8:0x328),ref)||!Read(event+0x24,owner))return false;
    const auto item=resolve(ref),storage=componentFor(reinterpret_cast<void*>(owner),"ZHitmanWeaponStorage");if(!item||!storage)return false;
    using Cleanup=void(__thiscall*)(void*);using Create=std::uintptr_t(__thiscall*)(void*,unsigned);using Queue=void(__thiscall*)(void*,void*);
    reinterpret_cast<Cleanup>(GameAddress::At(executable,0x257D90))(reinterpret_cast<void*>(storage));
    const auto action=reinterpret_cast<Create>(GameAddress::At(executable,0x1F4F30))(reinterpret_cast<void*>(player),0x10000026);
    unsigned id=0;if(!action||!Read(action+4,id)||id!=0x10000026)return false;
    // Exact 5F2D00 setup, with the selected item instead of GetRHandItem.
    // Ownership transfer and container notifications remain in the native action.
    if(!Write(action+0x10,item)||!Write(action+0x14,owner)||!Write(action+0x54,static_cast<unsigned char>(1))||
       !Write(action+0x58,36u)||!Write(action+0x5C,owner))return false;
    reinterpret_cast<Queue>(GameAddress::At(executable,0x1EC330))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(action));return true;
}
bool SetExplicitUse(bool value){const bool old=explicitUse;explicitUse=value;return old;}
void Configure(bool active,std::uintptr_t player){
    if(!active||currentPlayer.load()!=player){lastDestination={};destinationPlayer=0;destinationBody=0;}
    currentPlayer=player;enabled=active;
}
CrimeStats CrimeSnapshot(){return {crimeInstalled.load(),crimeCalls.load(),crimeSignals.load(),crimeRef.load(),crimeNativeMatches.load()};}
DiscoveryStats DiscoverySnapshot(){return {nearbyCalls.load(),nearbyOwners.load(),eventLists.load(),eventVisits.load(),nativeLookups.load(),discoveryFallbacks.load(),usabilityChecks.load(),generatedLists.load(),generatedEvents.load(),generatedFailures.load()};}
bool Available(std::uintptr_t player,std::uint32_t bodyRef){
    lastDestination={};destinationPlayer=player;destinationBody=bodyRef;
    return Find(player,bodyRef,lastDestination);
}
static bool DescribeDestination(std::uintptr_t player,NativeContextActions::Entry& out){
    out={};
    const auto kind=lastDestination.kind;
    const unsigned command=kind==3?38u:kind==2?37u:kind==6?39u:kind==7?45u:kind==4?58u:0u;
    if(!command)return false;std::uintptr_t text=0;Read(player+0x854+command*12,text);
    if(!NativeContextActions::Caption(executable,player,lastDestination.action,command,text,[](auto at,auto& v){return Read(at,v);},out.caption)&&
       !NativeContextActions::FallbackCaption(command,out.caption))return false;
    out.command=command;out.source=3;out.key=NativeContextActions::Key::X;
    out.owner=lastDestination.owner?lastDestination.owner:lastDestination.rail;
    out.event=lastDestination.action;return true;
}
bool MenuAction(std::uintptr_t player,std::uint32_t bodyRef,NativeContextActions::Entry& out){
    out={};return Available(player,bodyRef)&&DescribeDestination(player,out);
}
bool DestinationHint(std::uintptr_t player,std::uint32_t bodyRef,Target& out,NativeContextActions::Entry* entry){
    out={};if(!IdlePlayer(player)||player!=destinationPlayer||bodyRef!=destinationBody||!resolve(bodyRef))return false;
    const auto& d=lastDestination;
    const auto owner=d.ownerRef?resolve(d.ownerRef):d.rail;
    if(!owner||(d.ownerRef&&owner!=d.owner)||!WorldPosition(owner,out.position))return false;
    // Rail geometry has no action REF. Its validated identity is stable for dwell.
    out.ref=d.ownerRef?d.ownerRef:static_cast<std::uint32_t>(owner);
    return !entry||DescribeDestination(player,*entry);
}
bool ClothesAvailable(std::uintptr_t player,std::uint32_t bodyRef){
    if(!IdlePlayer(player)||!bodyRef)return false;
    const auto actor=resolve(bodyRef);unsigned char flags=0;
    // EnablePickupClothes 63F890 registers action4; raw flags alone also
    // describe unavailable/same-outfit clothes. Ask native CanDoAction via InRange.
    return actor&&Read(actor+0xA3C,flags)&&(flags&0xC)==0xC&&UsableAction(player,actor,4);
}
bool ContextHint(std::uintptr_t player,const float point[3],float radius,Target& out,NativeContextActions::Entry& entry){
    out={};entry={};if(!IdlePlayer(player)||!std::isfinite(radius)||radius<=0||radius>300)return false;
    const auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    if(!NativeContextActions::Current(executable,player,read,entry)){
        std::uintptr_t event=0,owner=0;unsigned type=0,command=0;
        if(!Read(player+0x830,event)||!Read(player+0x82C,owner)||!owner||!Read(player+0x828,command))return false;
        // The current primary event is omitted from the native alternatives.
        // It can still supply the exact localized caption for the short prompt.
        if(event&&Read(event+0x30,type)&&type!=0&&type!=9&&
           command>=2&&command<=60&&UsableEvent(player,owner,type,event)&&MappedCommand(player,type,event)==command&&
           NativeContextActions::SelectedCaption(executable,player,event,command,read,entry.caption)){
            entry.command=command;entry.key=NativeContextActions::Key::X;
        }else{
            // Manual traversal can retain only the selected owner.
            if(command!=32||!event){
                if(!actionFor||!Entry(owner,0x100,0xE6FC0))return false;
                event=FirstAction(owner,32);
            }
            if(!event||!Read(event+0x30,type)||type!=32||!UsableEvent(player,owner,type,event)||
               !NativeContextActions::SimpleCaption(executable,player,type,read,entry))return false;
        }
        entry.owner=owner;entry.event=event;
    }
    Target target{};if(!WorldPosition(entry.owner,target.position))return false;
    // UI identity only: no REF lookup/command is dispatched through this id.
    Consider(entry.owner,static_cast<std::uint32_t>(entry.owner),point,radius,nullptr,target,out);
    const bool outfit=entry.command==16||entry.command==17;
    if(out.ref&&(entry.command==32||outfit)){
        using Ref=unsigned(__thiscall*)(void*);
        const auto ref=reinterpret_cast<Ref>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(entry.owner));
        const unsigned type=outfit?4u:32u;
        if(!ref||resolve(ref)!=entry.owner||!UsableEvent(player,entry.owner,type,entry.event)){out={};return false;}
        out.ref=ref;out.nativeAction=out.action=type;out.event=entry.event;
    }
    return out.ref!=0;
}
bool Caption(std::uintptr_t player,const Target& target,NativeContextActions::Entry& out){
    out={};if(!IdlePlayer(player)||!target.ref||!resolve)return false;const auto owner=resolve(target.ref);
    if(!owner)return false;const auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    NativeContextActions::Entry current{};
    if(NativeContextActions::Current(executable,player,read,current)&&current.owner==owner&&current.event==target.event){out=current;return true;}
    const auto type=target.nativeAction;
    if(type==4&&!target.event&&GroundClothes(owner)&&GroundClothesAllowed(player,owner)){
        out.owner=owner;out.command=17;out.key=NativeContextActions::Key::X;
        return NativeContextActions::SelectedCaption(executable,player,0,out.command,read,out.caption)||
            NativeContextActions::FallbackCaption(out.command,out.caption);
    }
    if(!NativeContextActions::SimpleCaption(executable,player,type,read,out)){
        const auto command=MappedCommand(player,type,target.event);
        if(command<2||command>60||(type!=4&&(command==16||command==17))||
           !NativeContextActions::SelectedCaption(executable,player,target.event,command,read,out.caption))return false;
        out.command=command;out.key=NativeContextActions::Key::X;
    }
    out.owner=owner;out.event=target.event;return true;
}
void ObserveUse(bool active,bool,std::uint32_t){
    manualTraversal=active;
}
bool Nearby(std::uintptr_t player,const float hand[3],Target& out,float radius,unsigned onlyType,const float* direction){
    out={};if(!IdlePlayer(player))return false;
    if(!std::isfinite(radius)||radius<=0||radius>200)return false;
    for(unsigned a=0;a<3;++a)if(!std::isfinite(hand[a]))return false;
    std::uint32_t refs[4096]{};unsigned count=0;
    if(!NearbyRefs(player,refs,count))count=0;
    if(!onlyType||TraversalWorld::Type(onlyType))for(std::size_t c=0;c<TraversalWorld::cache.count&&count<4096;++c){
        const auto ref=TraversalWorld::cache.refs[c];bool found=false;for(unsigned i=0;i<count;++i)if(refs[i]==ref){found=true;break;}
        if(!found)refs[count++]=ref;
    }
    if(onlyType==4)for(std::size_t c=0;c<ClothesWorld::cache.count&&count<4096;++c){
        const auto ref=ClothesWorld::cache.refs[c];bool found=false;
        for(unsigned i=0;i<count;++i)if(refs[i]==ref){found=true;break;}
        if(!found)refs[count++]=ref;
    }
    ++nearbyCalls;
    for(unsigned i=0;i<count;++i){const auto owner=resolve(refs[i]);
        if(!owner)continue;
        if(onlyType==4&&GroundClothes(owner)&&(!Entry(owner,0x100,0xE6FC0)||!FirstAction(owner,4))){
            Target next{};next.nativeAction=next.action=4;
            if(WorldPosition(owner,next.position)){
                Target candidate{};
                Consider(owner,refs[i],hand,radius,direction,next,candidate);
                if(candidate.ref&&candidate.score<out.score&&GroundClothesAllowed(player,owner))out=candidate;
            }
            continue;
        }
        if(!Entry(owner,0x100,0xE6FC0))continue;
        ++nearbyOwners;const auto events=ReadOwnerEvents(owner);
        if(!onlyType&&(!events.complete||(events.types&(std::uint64_t(1)<<30)))){std::uintptr_t component=0;unsigned state=0;
            if(Lid(owner,component,state)){Target next{};next.nativeAction=LidAction;next.event=component;next.close=state==0;
                next.action=next.close?3u:2u;
                if(WorldPosition(owner,next.position))Consider(owner,refs[i],hand,radius,direction,next,out);
            }
        }
        for(unsigned type=2;type<=42;++type){
            if((onlyType&&type!=onlyType)||type==8||type==9||type==23||type==30)continue;
            // Item containers use26; the live weapon stash uses36
            // (ZHitmanWeaponStorage / CanPutWeapon5F24A0). Both use the right item.
            if(type==26){unsigned right=0;if(!Read(player+0x3A8,right)||!right)continue;}
            NearbyOwnerActions(owner,type,events,[&](std::uintptr_t action){
            bool close=type==3;bool containerAction=false;
            if(type==6||type==7){
                const auto component=componentFor(reinterpret_cast<void*>(owner),"BodyContainer");
                std::uintptr_t table=0,actualOwner=0;unsigned state=0;
                if(component){containerAction=true;if(!Read(component,table)||table!=GameAddress::At(executable,0x38A714)||
                    !Read(component+0x24,actualOwner)||actualOwner!=owner||!Read(component+0x38,state)||state>1)return;
                unsigned short message=0;unsigned openMessage=0,closeMessage=0;
                // BodyContainer command 5C78F0 dispatches these exact open/close messages.
                if(!action||!Read(action+0x34,message))return;
                Read(GameAddress::At(executable,0x5AEF80),openMessage);Read(GameAddress::At(executable,0x5AEF8C),closeMessage);
                if(message==0x862||(openMessage&&message==openMessage))close=false;
                else if(message==0x863||(closeMessage&&message==closeMessage))close=true;
                else return;
                if(close!=(state==0))return;}
            }
            if(!UsableEvent(player,owner,type,action))return;
            if(type==29&&!DoorClosingAction(owner,close))return;
            Target next{};next.event=action;next.nativeAction=type;next.action=containerAction?(close?3u:2u):type;next.height=type==6||type==7?.35f:.9f;if(!WorldPosition(owner,next.position))return;
            next.close=close;if(type==29)next.action=close?3u:2u;
            Consider(owner,refs[i],hand,radius,direction,next,out);
            });
        }
    }
    return out.ref!=0;
}
bool UseNearby(std::uintptr_t player,std::uint32_t playerRef,const float hand[3],float radius,unsigned onlyType,const float* direction){
    Target target{};
    return Nearby(player,hand,target,radius,onlyType,direction)&&UseTarget(player,playerRef,target);
}
bool CrouchedDoorOpen(std::uintptr_t player,std::uintptr_t owner,std::uintptr_t event,Target& out){
    out={};if(!IdlePlayer(player)||!owner||!event||!resolve||!Entry(owner,0x100,0xE6FC0))return false;
    bool found=false;OwnerActions(owner,29,[&](auto candidate){
        if(candidate==event&&UsableEvent(player,owner,29,candidate))found=true;
    });
    if(!found||MappedCommand(player,29,event)!=15)return false;
    unsigned char info[0x30]{};unsigned state=0,access[2]{};
    if(!DoorInfo(owner,info))return false;
    std::memcpy(&state,info,4);std::memcpy(access,info+0x0C,sizeof(access));
    // Native HMControl616B40 chooses Keyhole before its normal door branch.
    // For state1, lockedbyte+4=0 and no key/access refs at+C/+10, the standing
    // branch616D6B..616D7B is unconditionally OpenDoor2. Other doors retain
    // their native Unlock/PickLock/access behavior; never turn those into Open.
    if(state!=1||info[4]||access[0]||access[1])return false;
    using Ref=unsigned(__thiscall*)(void*);
    const auto ref=reinterpret_cast<Ref>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(owner));
    if(!ref||resolve(ref)!=owner||!WorldPosition(owner,out.position))return false;
    out.ref=ref;out.event=event;out.nativeAction=CrouchedDoorOpenAction;out.action=2;return true;
}
bool TargetAvailable(std::uintptr_t player,std::uint32_t playerRef,const Target& target){
    if(!IdlePlayer(player)||!playerRef||!target.ref||!resolve||resolve(playerRef)!=player)return false;
    const auto owner=resolve(target.ref);const auto type=target.nativeAction;
    if(type==4&&!target.event&&GroundClothes(owner))
        return (!Entry(owner,0x100,0xE6FC0)||!FirstAction(owner,4))&&GroundClothesAllowed(player,owner);
    if(!owner||!Entry(owner,0x100,0xE6FC0))return false;
    if(type==CrouchedDoorOpenAction){Target current{};
        return !target.close&&CrouchedDoorOpen(player,owner,target.event,current)&&current.ref==target.ref;}
    if(type==LidAction){std::uintptr_t component=0;unsigned state=0;
        return Lid(owner,component,state)&&component==target.event&&target.close==(state==0);}
    if(type==26){unsigned right=0;if(!Read(player+0x3A8,right)||!right)return false;}
    bool usable=false;OwnerActions(owner,type,[&](auto candidate){
        if(target.event==candidate&&UsableEvent(player,owner,type,candidate))usable=true;
    });
    if(!usable)return false;
    bool close=false;if(type==29&&(!DoorClosingAction(owner,close)||close!=target.close))return false;
    return true;
}
bool UseTarget(std::uintptr_t player,std::uint32_t playerRef,const Target& target){
    if(!TargetAvailable(player,playerRef,target))return false;
    if(!IdlePlayer(player)||!playerRef||!resolve||resolve(playerRef)!=player)return false;
    const auto owner=resolve(target.ref);const auto type=target.nativeAction;
    if(type==4&&!target.event&&GroundClothes(owner)){
        using PickupFn=void(__thiscall*)(void*,void*);
        reinterpret_cast<PickupFn>(GameAddress::At(executable,0x201AA0))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(owner));
        return true;
    }
    if(type==CrouchedDoorOpenAction){
        using DoorFn=void(__cdecl*)(void*,std::uint32_t);
        reinterpret_cast<DoorFn>(GameAddress::At(executable,0x1C1820))(reinterpret_cast<void*>(owner),playerRef);return true;
    }
    if(type==LidAction){
        std::uintptr_t component=0;unsigned state=0;
        if(!owner||!Entry(owner,0x100,0xE6FC0)||!Lid(owner,component,state)||
           component!=target.event||target.close!=(state==0))return false;
        // Body-container lid commands are synthesized by HMControl; the live
        // truck has action30 only, with no separate open/close ZAction event.
        using MessageFn=unsigned(__thiscall*)(void*,unsigned,void*);
        return reinterpret_cast<MessageFn>(GameAddress::At(executable,0x1C78F0))(reinterpret_cast<void*>(component),target.close?0x863:0x862,nullptr)!=0;
    }
    if(type==26){unsigned right=0;if(!Read(player+0x3A8,right)||!right)return false;}
    if(!owner||!Entry(owner,0x100,0xE6FC0))return false;
    std::uintptr_t action=0;
    OwnerActions(owner,type,[&](auto candidate){
        if(!action&&(!target.event||target.event==candidate)&&UsableEvent(player,owner,type,candidate))action=candidate;
    });
    if(!action)return false;
    if(type==4&&GroundClothes(owner)){
        // OperateObject's clothes branch at 6038A6 invokes this exact wrapper.
        // Generic Run would repeat the desktop InRange gate and silently exit.
        using PickupFn=void(__thiscall*)(void*,void*);
        reinterpret_cast<PickupFn>(GameAddress::At(executable,0x201AA0))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(owner));return true;
    }
    // A door's dynamic action29 can map to PickLock/Unlock as well as
    // Open/Close. Dispatch the mapped verb; opening is not lock picking.
    const auto command=MappedCommand(player,type,action);
    bool close=type==3;
    if(type==29&&(command==2||command==3)&&!DoorClosingAction(owner,close))return false;
    if(type==2||type==3||(type==29&&(command==2||command==3))){
        using DoorFn=void(__cdecl*)(void*,std::uint32_t);
        reinterpret_cast<DoorFn>(GameAddress::At(executable,(close?0x1C1850:0x1C1820)))(reinterpret_cast<void*>(owner),playerRef);return true;
    }
    struct Explicit {bool old=explicitUse;Explicit(){explicitUse=true;}~Explicit(){explicitUse=old;}} scope;
    // Run(52B890) routes generic actions through OperateObject. Linked talk
    // actions can re-enter their own action list indefinitely (7044/20964).
    // The desktop menu instead maps the event and uses HMControl's dispatcher.
    if(command<2||command>60||(type!=4&&(command==16||command==17)))return false;
    if(!Write(player+0x828,command)||!Write(player+0x82C,owner)||!Write(player+0x830,action))return false;
    using Dispatch=bool(__thiscall*)(void*);
    return reinterpret_cast<Dispatch>(GameAddress::At(executable,0x216280))(reinterpret_cast<void*>(player+0x81C))||
        ExecuteEventFallback(player,owner,action,command);
}
bool ExecuteEventFallback(std::uintptr_t player,std::uintptr_t owner,std::uintptr_t event,unsigned command){
    unsigned type=0,flags=0;std::uintptr_t actualOwner=0;
    if(!IdlePlayer(player)||!Entry(event,0x90,0x12B5E0)||!Entry(event,0x98,0x12B890)||
       !Read(event+0x24,actualOwner)||actualOwner!=owner||!Read(event+0x30,type)||!Read(event+0x48,flags)||(flags&5))return false;
    if(type==4&&command==17){
        if(!UsableEvent(player,owner,type,event))return false;
        // OperateObject's type-4 branch distinguishes an actor's outfit
        // (601B30: clothing object + actor) from a ground pile (601AA0).
        // Passing the actor to the ground-pile wrapper creates an action with
        // no clothing object and trips the native ChangeClothes assertion.
        if(!Entry(player,0x3D0,0x2036A0))return false;
        using Take=void(__thiscall*)(void*,void*);
        reinterpret_cast<Take>(GameAddress::At(executable,0x2036A0))(reinterpret_cast<void*>(player),reinterpret_cast<void*>(event));return true;
    }
    unsigned receiver=0;unsigned short message=0;
    if(type==6&&command==44&&Read(event+0x38,receiver)&&receiver&&resolve(receiver)&&Read(event+0x34,message)&&message&&
       UsableEvent(player,owner,type,event)){
        // Only Run's generic-message branch. Missing receiver/message would
        // recurse through OperateObject/RunMultiple instead of sending it.
        using Ref=unsigned(__thiscall*)(void*);using Run=void(__thiscall*)(void*,unsigned);
        const unsigned ref=reinterpret_cast<Ref>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(player));
        if(!ref||resolve(ref)!=player)return false;
        reinterpret_cast<Run>(GameAddress::At(executable,0x12B890))(reinterpret_cast<void*>(event),ref);return true;
    }
    return false;
}
bool Execute(std::uintptr_t player,std::uint32_t bodyRef,ReleaseFn release){
    Destination destination{};if(!release||!Find(player,bodyRef,destination))return false;
    const auto body=resolve(bodyRef);
    std::uintptr_t rail=0;
    if(!body||(destination.ownerRef&&resolve(destination.ownerRef)!=destination.owner)||
       (destination.kind==4&&(!Read(player+0x138C,rail)||rail!=destination.rail))||!release(bodyRef))return false;
    // Native HMControl 61666A/616688/6166A6 and the rail action 6030A0
    // invoke 601C90(kind,bodyRef,container). The completion at 609252 calls
    // CBodyContainer::StoreBody, preserving the mission's hidden-body state.
    start(reinterpret_cast<void*>(player),destination.kind,bodyRef,reinterpret_cast<void*>(destination.owner));
    std::uintptr_t manager=0,action=0;unsigned id=0;
    const bool accepted=Read(player+0x17C,manager)&&manager&&Read(manager+4,action)&&action&&Read(action+4,id)&&
        id==0x10000009;
    // Native OnStart may consume/rewrite actor/container fields immediately.
    // The exact arguments were validated before release; the new active
    // action ID is the acceptance receipt, not its transient setup fields.
    if(accepted&&destination.kind==7&&resolve(destination.ownerRef)==destination.owner&&Entry(destination.action,0x98,0x12B890))
        hide(reinterpret_cast<void*>(destination.action));
    return accepted;
}
}
