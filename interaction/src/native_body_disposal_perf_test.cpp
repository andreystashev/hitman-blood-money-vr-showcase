#define BODY_GRAB_TEST
#include "native_body_disposal.cpp"
#include <cassert>
#include <cstdio>

namespace BodyGrab {bool IsBodyHeld(std::uintptr_t,std::uint32_t,std::uint32_t){return false;}}
namespace {
template<class T>void Put(void* p,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(p)+off,&value,sizeof(value));}
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
constexpr unsigned Count=96;
struct Owner {unsigned char object[0x40]{},geometry[0x60]{},action[0x100]{},list[8]{};};
Owner owners[Count];void* player=nullptr;void* derivedProvider=nullptr;void* extraAction=nullptr;unsigned ranges=0,gets=0,components=0;bool opaqueProvider=false;
bool doorRange=true;unsigned doorCommand=15,doorOpens=0;unsigned char doorInfo[0x30]{};
std::uintptr_t __cdecl Resolve(unsigned ref){return ref==47?Ptr(player):ref>=1000&&ref<1000+Count?Ptr(owners[ref-1000].object):0;}
unsigned __thiscall DoorRef(void* object){assert(object==owners[0].object);return 1000;}
unsigned __thiscall DoorMapper(void* control,unsigned type,void* event,bool mutate){
    assert(Ptr(control)==Ptr(player)+0x81C&&type==29&&event==owners[0].action&&!mutate);return doorCommand;}
unsigned __thiscall DoorMessage(void* object,unsigned message,void* info,void* second){
    assert(object==owners[0].object&&message==123&&!second);std::memcpy(info,doorInfo,sizeof(doorInfo));return 1;}
void __cdecl OpenDoor(void* object,unsigned actor){assert(object==owners[0].object&&actor==47);++doorOpens;}
std::uintptr_t __attribute__((thiscall)) Get(void* object,unsigned type){
    ++gets;for(auto& owner:owners)if(object==owner.object){unsigned actual=0;std::uintptr_t array=0;
        std::memcpy(&array,owner.action+0xF4,4);
        if(owner.action[0x52]&&array){unsigned count=0;std::memcpy(&count,reinterpret_cast<void*>(array),4);
            assert(count<=256);
            for(unsigned i=0;i<count;++i){std::uintptr_t action=0;std::memcpy(&action,reinterpret_cast<void*>(array+4+i*4),4);
                std::memcpy(&actual,reinterpret_cast<void*>(action+0x30),4);if(type==~0u||type==actual)return action;}
            return 0;
        }
        std::memcpy(&actual,owner.action+0x30,4);
        return type==actual||(opaqueProvider&&type==~0u&&object==owners[0].object)?Ptr(owner.action):0;}
    return 0;
}
std::uintptr_t __attribute__((thiscall)) Component(void* object,const char* name){++components;
    if(derivedProvider&&object==owners[0].object&&!std::strcmp(name,"Action"))return Ptr(derivedProvider);
    if(!std::strcmp(name,"Action"))for(auto& owner:owners)if(object==owner.object)return Ptr(owner.action);
    return 0;}
bool __fastcall Range(void* action,void*,void* hero){assert(hero==player);++ranges;
    unsigned type=0;std::memcpy(&type,static_cast<unsigned char*>(action)+0x30,4);if(type==29&&!doorRange)return false;
    if(action==extraAction)return true;
    for(auto& owner:owners)if(action==owner.action)return true;assert(false);return false;
}
void DenseDiscovery(){
    const auto exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5B0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(exe);
    const auto base=Ptr(exe);unsigned char hero[0x1600]{},gameData[0xA48]{},manager[8]{},nearTable[0x1C]{},block[16+Count*4]{};
    unsigned char system[8]{},pool[20]{},objects[Count*4]{},serials[Count*2]{};
    player=hero;ranges=gets=components=0;
    BodyDisposal::executable=base;BodyDisposal::resolve=Resolve;BodyDisposal::actionFor=Get;BodyDisposal::componentFor=Component;
    BodyDisposal::Configure(true,Ptr(hero));ClothesWorld::cache.Begin(0,0);TraversalWorld::cache.Begin(0,0);
    Put(exe,0x42083C,Ptr(gameData));Put(gameData,0xA40,Ptr(hero));
    Put(hero,0,base+0x390E8C);Put(exe,0x390E8C+0x3CC,base+0x1FA4A0);Put(hero,0x17C,Ptr(manager));
    Put(hero,0x3C8,Ptr(nearTable));Put(nearTable,4,Ptr(block));Put(nearTable,8,Ptr(block));
    Put(nearTable,0xC,Count);Put(nearTable,0x10,Count);Put(nearTable,0x14,Count);Put(nearTable,0x18,1u);Put(block,8,Count);
    Put(exe,0x380000+0x100,base+0xE6FC0);Put(exe,0x377C54+0x90,base+0x12B5E0);Put(exe,0x377C54+0x94,base+0x12B980);Put(exe,0x377C54+0x98,base+0x12B890);
    exe[0x12B5E0]=0xB8;Put(exe,0x12B5E1,Ptr(reinterpret_cast<void*>(&Range)));exe[0x12B5E5]=0xFF;exe[0x12B5E6]=0xE0;
    Put(exe,0x4BA0B8,Ptr(system));Put(system,4,Ptr(pool));Put(pool,4,4u);Put(pool,8,Count);Put(pool,12,Ptr(objects));Put(pool,16,Ptr(serials));
    for(unsigned i=0;i<Count;++i){auto& owner=owners[i];owner={};
        Put(block,16+i*4,1000+i);Put(owner.object,0,base+0x380000);Put(owner.object,4,Ptr(owner.geometry));Put(owner.object,8,Ptr(owner.list));
        const float identity[]{0.f,0.f,1.f,0.f,1.f,0.f,1.f,0.f,0.f},position[]{20.f+float(i),0.f,0.f};
        Put(owner.geometry,0,identity);Put(owner.geometry,0x24,position);
        Put(owner.action,0,base+0x377C54);Put(owner.action,0x24,Ptr(owner.object));Put(owner.action,0x30,5u);
        // Actual live NPC layout: +52=1 and +F4 points at the shared inline
        // native action array. This is ordinary caching, not an opaque source.
        Put(owner.action,0x52,std::uint8_t(1));Put(owner.action,0xF4,Ptr(owner.action)+0x70);
        Put(owner.action,0x70,1u);Put(owner.action,0x74,Ptr(owner.action));
        Put(owner.list,2,std::uint8_t(2));const std::uint8_t id[]{std::uint8_t(i+1),0,0};Put(owner.list,3,id);Put(objects,i*4,Ptr(owner.action));
    }
    const auto before=BodyDisposal::DiscoverySnapshot();BodyDisposal::Target target{};const float hand[] {0.f,0.f,0.f};
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200)&&target.ref==1000&&target.nativeAction==5);
    const auto after=BodyDisposal::DiscoverySnapshot();
    assert(after.owners-before.owners==Count&&after.eventLists-before.eventLists==Count&&after.events-before.events==Count);
    assert(after.nativeLookups-before.nativeLookups==Count&&after.fallbacks==before.fallbacks&&gets==Count&&ranges==Count&&components==Count);
    assert(after.generatedLists-before.generatedLists==Count&&after.generatedEvents-before.generatedEvents==Count&&after.generatedFailures==before.generatedFailures);
    // Discovery is not an availability cache: a state change between hands is
    // visible immediately, without waiting for a frame/time-based expiration.
    Put(owners[0].action,0x48,1u);
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200)&&target.ref==1001);
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200,4)==false); // no per-type GetAction probes for missing types
    assert(gets==Count*2);
    // A recycled event is not followed, even if the native type getter could
    // still return a stale pointer. Another valid owner remains selectable.
    Put(serials,2,std::uint16_t(1));Put(owners[1].action,0x52,std::uint8_t(0));
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200)&&target.ref==1002);
    // An unreadable owner iterator retains the verified legacy lookup path.
    Put(owners[0].object,8,std::uintptr_t(0));Put(owners[0].action,0x48,0u);
    const auto fallbackBefore=BodyDisposal::DiscoverySnapshot();
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200,5)&&target.ref==1000);
    assert(BodyDisposal::DiscoverySnapshot().fallbacks==fallbackBefore.fallbacks+1);
    // The native finder can receive a generated array from its owner. Its
    // empty packed list must not suppress procedural interaction commands.
    Put(owners[0].object,8,Ptr(owners[0].list));Put(owners[0].list,2,std::uint8_t(1));Put(owners[0].action,0x52,std::uint8_t(0));opaqueProvider=true;
    const auto opaqueBefore=BodyDisposal::DiscoverySnapshot();
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200,5)&&target.ref==1000);
    assert(BodyDisposal::DiscoverySnapshot().fallbacks==opaqueBefore.fallbacks+1);
    opaqueProvider=false;Put(owners[0].list,2,std::uint8_t(2));Put(owners[0].action,0x52,std::uint8_t(1));Put(owners[0].action,0xF4,std::uintptr_t(0));
    const auto generatedBefore=BodyDisposal::DiscoverySnapshot();
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200,5)&&target.ref==1000);
    assert(BodyDisposal::DiscoverySnapshot().fallbacks==generatedBefore.fallbacks+1);
    assert(BodyDisposal::DiscoverySnapshot().generatedFailures==generatedBefore.generatedFailures+1);
    // The generated array can include a mission action absent from the packed
    // list. Its type must remain selectable, with native first-event choice.
    unsigned char generatedAction[0x100]{};std::memcpy(generatedAction,owners[0].action,sizeof(generatedAction));
    Put(generatedAction,0x30,41u);extraAction=generatedAction;
    Put(owners[0].list,2,std::uint8_t(1));Put(owners[0].action,0xF4,Ptr(owners[0].action)+0x70);
    Put(owners[0].action,0x70,2u);Put(owners[0].action,0x78,Ptr(generatedAction));
    const auto listedBefore=BodyDisposal::DiscoverySnapshot();
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200,41)&&target.ref==1000&&target.event==Ptr(generatedAction));
    assert(BodyDisposal::DiscoverySnapshot().fallbacks==listedBefore.fallbacks);
    // Permissions and array contents are read again for the next hand.
    Put(generatedAction,0x48,1u);assert(!BodyDisposal::Nearby(Ptr(hero),hand,target,200,41));Put(generatedAction,0x48,0u);
    Put(owners[0].action,0x70,1u);assert(!BodyDisposal::Nearby(Ptr(hero),hand,target,200,41));
    Put(owners[0].list,2,std::uint8_t(2));extraAction=nullptr;
    // Derived Action provider is not one of the accepted packed events, but
    // its native finder can still return a usable ordinary mission action.
    Put(owners[0].action,0x52,std::uint8_t(0));unsigned char provider[0x60]{};
    Put(provider,0,base+0x380800);Put(exe,0x380800+0x94,base+0x12B980+1);derivedProvider=provider;
    const auto derivedBefore=BodyDisposal::DiscoverySnapshot();
    assert(BodyDisposal::Nearby(Ptr(hero),hand,target,200,5)&&target.ref==1000);
    assert(BodyDisposal::DiscoverySnapshot().fallbacks==derivedBefore.fallbacks+1);derivedProvider=nullptr;
    // Door type29 normally maps to Keyhole15 in a crouch. Only the verified
    // ordinary unlocked closed descriptor may offer Open2 as a companion.
    const auto jump=[&](unsigned rva,void* fn){exe[rva]=0xB8;Put(exe,rva+1,Ptr(fn));exe[rva+5]=0xFF;exe[rva+6]=0xE0;};
    jump(0x2172F0,reinterpret_cast<void*>(&DoorMapper));jump(0xE7770,reinterpret_cast<void*>(&DoorMessage));
    jump(0xE5BC0,reinterpret_cast<void*>(&DoorRef));jump(0x1C1820,reinterpret_cast<void*>(&OpenDoor));
    Put(hero,0x81C,base+0x390E5C);Put(hero,0xB64,0x800u);Put(hero,0x828,15u);Put(exe,0x5AE07C,123u);Put(exe,0x380000+0x120,base+0xE7770);
    auto& door=owners[0];Put(door.action,0x30,29u);Put(door.action,0x52,std::uint8_t(1));Put(door.action,0xF4,Ptr(door.action)+0x70);
    Put(door.action,0x70,1u);Put(door.action,0x74,Ptr(door.action));Put(doorInfo,0,1u);
    BodyDisposal::Target open{};assert(BodyDisposal::CrouchedDoorOpen(Ptr(hero),Ptr(door.object),Ptr(door.action),open));
    assert(open.ref==1000&&open.event==Ptr(door.action)&&open.action==2&&open.nativeAction==BodyDisposal::CrouchedDoorOpenAction);
    assert(BodyDisposal::UseTarget(Ptr(hero),47,open)&&doorOpens==1);
    unsigned stance=0,current=0;std::memcpy(&stance,hero+0xB64,4);std::memcpy(&current,hero+0x828,4);assert(stance==0x800&&current==15);
    doorInfo[4]=1;assert(!BodyDisposal::UseTarget(Ptr(hero),47,open)&&doorOpens==1);doorInfo[4]=0;
    for(unsigned offset:{0x0Cu,0x10u}){Put(doorInfo,offset,7u);assert(!BodyDisposal::CrouchedDoorOpen(Ptr(hero),Ptr(door.object),Ptr(door.action),target));Put(doorInfo,offset,0u);}
    Put(doorInfo,0,0u);assert(!BodyDisposal::CrouchedDoorOpen(Ptr(hero),Ptr(door.object),Ptr(door.action),target));Put(doorInfo,0,1u);
    doorCommand=2;assert(!BodyDisposal::CrouchedDoorOpen(Ptr(hero),Ptr(door.object),Ptr(door.action),target));doorCommand=15;
    doorRange=false;assert(!BodyDisposal::UseTarget(Ptr(hero),47,open)&&doorOpens==1);doorRange=true;
    Put(door.action,0x48,4u);assert(!BodyDisposal::UseTarget(Ptr(hero),47,open)&&doorOpens==1);Put(door.action,0x48,0u);
    BodyDisposal::Configure(false,0);BodyDisposal::executable=0;player=nullptr;VirtualFree(exe,0,MEM_RELEASE);
}
}
int main(){
    (void)&BodyDisposal::CanAction;(void)&BodyDisposal::RunAction;(void)&BodyDisposal::QueryDragged;
    DenseDiscovery();std::puts("Dense native actions: one owner event walk, actual types only, stable precedence, fresh permission/recycle checks and legacy fallback PASS");
}
