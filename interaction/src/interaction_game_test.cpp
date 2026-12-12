#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "interaction_game.hpp"
#include "item_policy.hpp"
#include "../../hands/src/hand_contact.hpp"
#include "../../src/gameplay_camera_fixture.hpp"
#include "../../src/native_reference.hpp"
#include "../../src/native_melee_action.hpp"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <utility>
#include <initializer_list>
#include <cmath>
#include <cwchar>
#include <vector>
#if defined(INTERACTION_DROP_GUARD_TEST)
#include "MinHook.h"
#endif

namespace {
using namespace InteractionGame;
unsigned char* image{};
unsigned char player[0x1600]{},otherPlayer[0x1600]{},data[0x6980]{},sys[0xC0]{},engine[0xC0]{},menu[8]{},gui[0x320]{};
GameplayCameraFixture cameraControl;
unsigned char modifier[0x310]{},baseGeom[0x80]{},inventory[0x200]{},nearTable[0x1C]{},nearBlock[0x200]{},inventoryBlock[0x200]{};
unsigned char objects[5][0x200]{},templates[5][0x200]{},physics[0x100]{};
unsigned char caseLocator[0x70]{},packedLocator[0x70]{};
unsigned char outlineActor[0x1000]{};
unsigned char ammoItem[0x200]{},ammoTemplate[0x200]{},ammoStack[0x200]{};bool ammoAlive=false,deleted[5]{};unsigned convertedDeletes=0;
unsigned char damagedActor[0x920]{};unsigned damageWeaponTypeQueries=0;
unsigned char particles[5*0x34]{};
unsigned char pickupAction[0x60]{};
unsigned char levelControl[0x200]{};
unsigned char replacementControl[0x200]{};
unsigned char wall[0x80]{};
unsigned char sceneRoot[0x50]{},sceneGroup[0x50]{},locatorPool[0x20]{},locators[4][0x70]{};
unsigned char actorModel[0x300]{},actorBones[4*0x30]{},actorLookup[64]{},actorRoot[0x54]{};
unsigned char barrelMarker[0x50]{},elevator[0x60]{},elevatorGeometry[0x54]{};
Transform poses[5]{};Geometry geometry{};std::uint32_t invRefs[16]{};int invCount{};
Transform physicalPoses[5]{};unsigned bodyResets=0,zeroVelocities=0;
unsigned dartNotifications=0;
unsigned itemCompletions=0;bool replaceSceneOnPickup=false,deleteOnPickup=false;
bool consumeOnCompletion=false;

float lastVerticalDisplacement=0;
float lastImpulseBasis[9]{};
bool flattenDeferredRoot=false;
unsigned callbacks{},acks{},adds{},attachments{},slips{},drops{},states{},velocities{},pickupNotifications{},weaponStates{};bool failAttach{},failState{},failAdd{},swapRoot{},cannotDrop{};
DWORD dropDelay=0;
DWORD nativeThread{};Context last{};Command requested{};bool accepted{};unsigned long currentFrame{};
bool captureDisplay=false,displayValid=false;DisplayItem displayItem{};
bool captureHolster=false;wchar_t holsterCaption[2][64]{};
bool captureWire=false,wantWire=false,nativeWire=false;
unsigned wireOn=0,wireOff=0,wireComponentLookups=0;unsigned char wireGroundObject[0x40]{},wireGeometries[4][0x70]{},wireParts[3][8]{};
auto& wireGroundGeometry=wireGeometries[0];
bool captureSweep=false,sweepValid=false,sweepHit=false;float sweepFraction=1,sweepNormal[3]{};
std::uint32_t outlineRef=0;bool outlineValid=false;PickupOutlineBridge::Item outlineItem{};
bool staleAttachedRoot=false;
bool bodyReady=true;
bool surfaceHit=false,expectPlacement=false;
bool registrationNoOp=false;
bool replaceControlOnBomb=false,replaceSceneOnBomb=false,consumeMineOnRegister=false,missingMine=false,reenterOnBomb=false;
unsigned bombPlacedNotifications=0,hitmanPlacedNotifications=0;
std::uint32_t surfaceRef=20;float surfaceFraction=.5f;
unsigned mineRegistrations=0,mineRemovals=0,surfaceQueries=0;
bool diagonalSurface=false,ownMineOcclusion=false,exitingSurface=false;
bool horizontalSurface=false;float tabletopHeight=0;
bool captiveWallSweep=false;float wallAfterCaptiveZ=0;
bool tableClutterSweep=false,wallBehindClutter=false;
unsigned detonatorUses=0;
bool freshAlive[2]{};unsigned factoryCalls=0,destroyCalls=0,failFactoryCall=0;bool failPeerVerification=false,failSlip=false,foreignAfterAdd=false;
Item acknowledgedHands[2]{};bool haveAcknowledgedHands=false;
void Require(bool condition,const char* message){if(!condition){std::fprintf(stderr,"FAIL: %s\n",message);ExitProcess(1);}}
template<class T> void Put(void* memory,std::size_t offset,T value){std::memcpy(static_cast<unsigned char*>(memory)+offset,&value,sizeof(value));}
void Pointer(void* memory,std::size_t offset,void* value){Put(memory,offset,reinterpret_cast<std::uintptr_t>(value));}
template<class T> T Get(void* memory,std::size_t offset){T value{};std::memcpy(&value,static_cast<unsigned char*>(memory)+offset,sizeof(value));return value;}
void Jump(std::uintptr_t rva,void* fn){unsigned char code[]{0xE9,0,0,0,0};const auto relative=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(fn)-reinterpret_cast<std::uintptr_t>(image+rva)-5);std::memcpy(code+1,&relative,4);std::memcpy(image+rva,code,5);}
void Prefix(std::uintptr_t rva,const char* hex){const auto nibble=[](char c)->unsigned{return c<='9'?c-'0':c-'a'+10;};for(std::size_t i=0;i<std::strlen(hex)/2;++i)image[rva+i]=static_cast<unsigned char>((nibble(hex[i*2])<<4)|nibble(hex[i*2+1]));}
#if defined(INTERACTION_DROP_GUARD_TEST)
constexpr std::uintptr_t sightCheck=0x232830,sightCaller=0x23E8F3,rightFirearm=0x11DBF0;
constexpr std::uintptr_t allowedCheck=0x1F6E70,allowedCaller=0x1F7E0F;
unsigned char witness[0x9D9]{};
unsigned sightChecks=0,sightReports=0;
void* observedWeapon=nullptr;
unsigned allowedRifleTemplate=0;
void* __fastcall StockRightFirearm(void* slot,void*){
    Require(slot==player+0x348,"native firearm accessor receives right hand slot");
    const auto ref=Get<std::uint32_t>(slot,0x60);
    return ref==0||ref>5?nullptr:objects[ref-1];
}
void __fastcall StockSight(void* actor,void* weapon,float distance){
    Require(actor==witness,"native sight check receives observer and distance");
    ++sightChecks;
    const auto left=Get<std::uint32_t>(player,0x328);
    if(!weapon&&left&&left<=5)weapon=objects[left-1];
    if(!weapon)return;
    const auto templ=Get<std::uint32_t>(weapon,0x50);
    Require(templ>=11&&templ<=15,"native sight gets a real fixture firearm");
    const auto size=Get<int>(templates[templ-11],0x50);
    witness[0x9D8]&=~2u;
    if(distance>(size==1?8.f:2.f))return;
    if(!(Get<unsigned>(player,0xB7C)&0x2000000u)){witness[0x9D8]&=~3u;return;}
    witness[0x9D8]|=2u;
    observedWeapon=weapon;
    ++sightReports;
}
bool __fastcall StockWeaponsAllowed(void* actor,void* right){
    Require(actor==player,"native disguise restriction receives the current player");
    const auto permitted=[](void* weapon){
        if(!weapon)return true;
        const auto templ=Get<unsigned>(weapon,0x50);
        return templ==allowedRifleTemplate||(templ>=11&&templ<=15&&Get<int>(templates[templ-11],0x50)==0);
    };
    const auto left=Get<unsigned>(player,0x328);
    return permitted(right)&&permitted(left&&left<=5?objects[left-1]:nullptr);
}
void SetupNativeSight(){
    // Reproduce the verified prologues and calls so both actual MinHook
    // trampolines and the exact return-address guards run in the fixture.
    Prefix(sightCheck,"a10000000081ecb400000055568bf18b88400a00008b1157ff92cc040000");
    Pointer(image+sightCheck,1,image+0x42083C);
    Prefix(sightCheck+30,"ffb424c40000008bce8bd0"); // actor, returned weapon, distance
    Jump(sightCheck+41,reinterpret_cast<void*>(&StockSight));image[sightCheck+41]=0xE8;
    Prefix(sightCheck+46,"5f5e5d81c4b4000000c20400");
    Prefix(rightFirearm,"8b814803000081c148030000");
    Jump(rightFirearm+12,reinterpret_cast<void*>(&StockRightFirearm));
    Pointer(image+0x390E8C,0x4CC,image+rightFirearm);
    Prefix(sightCaller-8,"56578bf18b7c240c");
    Prefix(sightCaller,"f686d8090000017408578bce");
    Jump(sightCaller+12,image+sightCheck);image[sightCaller+12]=0xE8;
    Prefix(sightCaller+17,"5f5ec20400");
    Prefix(allowedCheck,"83ec1053568bf18b0657ff90cc0400008bce8bd0");
    Jump(allowedCheck+20,reinterpret_cast<void*>(&StockWeaponsAllowed));image[allowedCheck+20]=0xE8;
    Prefix(allowedCheck+25,"5f5e5b83c410c3");
    Prefix(allowedCaller-13,"568bf1c7867c0b000000000000");
    Jump(allowedCaller,image+allowedCheck);image[allowedCaller]=0xE8;
    Prefix(allowedCaller+5,"84c0750a818e7c0b0000000000025ec3");
}
void ObserveWeapon(float distance,bool sawPlayer){
    witness[0x9D8]=sawPlayer?1:0;
    sightReports=sightChecks=0;
    observedWeapon=nullptr;
    reinterpret_cast<void(__thiscall*)(void*)>(image+allowedCaller-13)(player);
    reinterpret_cast<void(__thiscall*)(void*,float)>(image+sightCaller-8)(witness,distance);
}
unsigned nativeDiscardCalls[2]{},nativeDiscardAudio[2]{};bool nativeDiscardSilent=false;
void DiscardSideEffects(void* actor,int hand,bool silent){
    ++nativeDiscardCalls[hand];nativeDiscardSilent=silent;
    Put(actor,hand?0x3A8:0x328,std::uint32_t(0));
    Put(actor,hand?0x3AC:0x32C,static_cast<unsigned char>(0));
    if(!silent)++nativeDiscardAudio[hand];
}
void __fastcall NativeDiscardLeft(void* actor,void*,bool silent){
    Require(actor==player||actor==otherPlayer,"left discard thiscall actor");DiscardSideEffects(actor,0,silent);
}
void __fastcall NativeDiscardRight(void* actor,void*,bool silent){
    Require(actor==player||actor==otherPlayer,"right discard thiscall actor");DiscardSideEffects(actor,1,silent);
}
void DiscardStub(std::uintptr_t rva,int hand,void* fn){
    // Execute the real entry's PUSH/MOV/read prefix through MinHook's
    // trampoline. Undo its PUSH before tail-jumping to the native side effects.
    const unsigned char prefix[]{0x56,0x8b,0xf1,0x8a,0x86,static_cast<unsigned char>(hand?0x45:0x46),0x13,0,0,0x5e};
    std::memcpy(image+rva,prefix,sizeof(prefix));Jump(rva+sizeof(prefix),fn);
}
void NativeDiscard(int hand,void* actor,bool silent){
    using Call=void(__thiscall*)(void*,bool);
    reinterpret_cast<Call>(image+(hand?0x201270:0x1EC1E0))(actor,silent);
}
void* __cdecl Resolve(std::uint32_t ref);
void* __fastcall NativeRawLeft(void* actor,void*){return Resolve(Get<std::uint32_t>(actor,0x328));}
void* FireLeftSelection(void* actor){
    using Call=void*(__cdecl*)(void*);
    return reinterpret_cast<Call>(image+0x23114A)(actor);
}
#endif
void Id(std::uintptr_t rva,std::uint32_t id){image[rva]=0xB8;std::memcpy(image+rva+1,&id,4);image[rva+5]=0xC3;}
void Mutating(){Require(GetCurrentThreadId()==nativeThread,"native mutation outside tick thread");}
int Index(void* object){for(int i=0;i<5;++i)if(object==objects[i])return i;return -1;}
void SyncInventory(){Pointer(inventory,0x54,invCount?inventoryBlock:nullptr);Pointer(inventory,0x58,invCount?inventoryBlock:nullptr);Put(inventory,0x5C,16);Put(inventory,0x60,16);Put(inventory,0x64,invCount);Put(inventory,0x68,1);Pointer(inventoryBlock,4,nullptr);Put(inventoryBlock,8,invCount);for(int i=0;i<invCount;++i)Put(inventoryBlock,0x10+i*4,invRefs[i]);}
void RemoveInventory(std::uint32_t ref){for(int i=0;i<invCount;++i)if(invRefs[i]==ref){invRefs[i]=invRefs[--invCount];break;}SyncInventory();}
unsigned selectedDose=0;
void __fastcall SelectDose(void* actor,void*,unsigned ref){
    Mutating();Require(actor==player,"native dose targets the current player");
    selectedDose=ref;RemoveInventory(ref);
}
void* __cdecl Resolve(std::uint32_t ref){if(ref==40)return outlineActor;if(ref==90)return elevator;if(ref==32)return ammoStack;if(ref==30)return ammoAlive?ammoItem:nullptr;if(ref==31)return ammoTemplate;if(ref>=1&&ref<=5&&deleted[ref-1])return nullptr;if(ref==2&&missingMine)return nullptr;if(ref>=1&&ref<=5)return ref<=3||freshAlive[ref-4]?objects[ref-1]:nullptr;if(ref>=11&&ref<=15)return templates[ref-11];if(ref==7)return player;if(ref==20)return wall;return nullptr;}
std::uint32_t __fastcall Ref(void* actor,void*){if(actor==ammoStack)return 32;if(actor==ammoItem)return 30;if(actor==player)return 7;for(int i=0;i<5;++i)if(actor==templates[i])return std::uint32_t(11+i);const int i=Index(actor);Require(i>=0,"GetRef ABI");return static_cast<std::uint32_t>(i+1);}
void __fastcall Root(void* object,void*,float* basis,float* position){const int index=Index(object);Require(index>=0||object==outlineActor,"item root object");const auto& pose=object==outlineActor?geometry.bodyWorld:poses[index];std::memcpy(basis,pose.basis,36);std::memcpy(position,pose.position,12);}
Transform Pose(float x);
void __fastcall Marker(void* object,void*,float* basis,float* position){Require(object==barrelMarker,"projectile locator local transform");const float local[9]={0,0,1,0,1,0,1,0,0};std::memcpy(basis,local,36);position[0]=position[1]=0;position[2]=120;}
void __fastcall Chamber(void* object,void*,bool present){Mutating();Require(Index(object)>=0,"native chamber setter thiscall/bool ABI");Put(object,0x98,static_cast<unsigned char>(present&&Get<int>(object,0x94)>0));}
int __cdecl Type(void* object){Require(Index(object)>=0,"native item type dispatcher cdecl/item ABI");return Get<int>(Resolve(Get<std::uint32_t>(object,0x50)),0x160);}
int __fastcall DamageWeaponType(void* weapon,void*){
    Require(Index(weapon)>=0&&!deleted[Index(weapon)],"NPC damage history must never dispatch a deleted weapon");
    ++damageWeaponTypeQueries;return Type(weapon);
}
void DamageFrom(std::uint32_t ref){
    auto* weapon=Resolve(ref);Require(weapon&&Index(weapon)>=0,"shot records an exact live damage weapon");
    // Native ZHM3Actor records a raw pointer, independently of inventory REFs.
    Pointer(damagedActor,0x914,weapon);
    auto* table=Get<void*>(weapon,0);Pointer(table,0x338,reinterpret_cast<void*>(&DamageWeaponType));
}
void RequireRetiredDamageWeapon(std::uint32_t ref){
    auto* weapon=Get<void*>(damagedActor,0x914);
    Require(weapon==objects[ref-1]&&Resolve(ref)==weapon&&!deleted[ref-1],
        "retired damage weapon remains the same live scene object");
    Require(Get<unsigned>(weapon,0x58)==7&&Get<int>(weapon,0x4C)==2,
        "retirement preserves damage owner and the hidden native state");
    for(int i=0;i<invCount;++i)Require(invRefs[i]!=ref,"retired object has no selectable inventory row");
    Require(Get<unsigned>(player,0x328)!=ref&&Get<unsigned>(player,0x3A8)!=ref,"retired object is detached from both hands");
    for(std::size_t i=0;i<last.candidateCount;++i)Require(last.candidates[i].ref!=ref,"retired hidden weapon is not a physical pickup candidate");
    if(ItemPolicy::Firearm(Type(weapon)))Require(Get<int>(weapon,0x94)==0,"retired firearm cannot credit its cartridges twice");
    // The actual failing native path calls RTTI +34 then weapon type +338
    // long after put animation/Inventory::RemoveItem have completed.
    auto* table=Get<void*>(weapon,0);using Class=unsigned(__thiscall*)(void*);using ItemType=int(__thiscall*)(void*);
    const auto queries=damageWeaponTypeQueries;
    Require(reinterpret_cast<Class>(Get<std::uintptr_t>(table,0x34))(weapon)==0x110&&
        reinterpret_cast<ItemType>(Get<std::uintptr_t>(table,0x338))(weapon)==Type(weapon)&&damageWeaponTypeQueries==queries+1,
        "ShouldActorBleed-like virtual dispatch remains callable through the persistent raw pointer");
}
void __fastcall SetRoot(void* object,void*,const float* basis,const float* position){Mutating();const int index=Index(object);Require(index>=0,"SetRoot ABI");std::memcpy(poses[index].basis,basis,36);std::memcpy(poses[index].position,position,12);}
void* __fastcall Find(void* object,void*,const char* name){if(object==player&&std::strcmp(name,"Inventory")==0)return inventory;if(Index(object)>=0&&std::strcmp(name,"Action")==0)return physics;if(bodyReady&&Index(object)>=0&&std::strcmp(name,"QRigidBody")==0)return physics;
    if(captureWire&&object==objects[1]&&std::strstr(name,"_Part_"))++wireComponentLookups;
    return nullptr;} // 4E6FC0 finds components, never geometry by name.
unsigned __fastcall WireSymbol(void* object,void*,const char* name,unsigned zero,const char*,unsigned line){
    Require(object==engine&&!zero&&line==1,"wire native message symbol ABI");return !std::strcmp(name,"MSG_ACTIVATEPIANOWIRE")?101u:102u;
}
void __fastcall WireSend(void* object,void*,unsigned ref,unsigned message,void* payload){
    Mutating();Require(object==player&&ref==2&&!payload&&(message==101||message==102),"wire message targets only the held item, no NPC action");message==101?++wireOn:++wireOff;
}
void __fastcall WireFlags(void* geometry,void*,unsigned add,unsigned remove){
    Mutating();
    Require((geometry==wireGroundGeometry||geometry==caseLocator||geometry==packedLocator)&&!(add&remove),
        "visibility changes target only the verified item geometry");
    Put(geometry,0x3C,(Get<unsigned>(geometry,0x3C)|add)&~remove);
}
void __fastcall CaseGrip(void* object,void*,float* basis,float* position,unsigned bone){
    Require(object==objects[2]&&(bone==31||bone==32),"case grip uses the receiving hand");
    const auto grip=Pose(0);
    std::memcpy(basis,grip.basis,36);std::memcpy(position,grip.position,12);
}
void __fastcall AttachCaseModel(void* actor,void*,void* locator,unsigned bone,const float*,const float*){
    Require(actor==player&&locator==caseLocator&&(bone==31||bone==32),"attach only the case shell to the receiving hand");
    Put(modifier,0x14,1u);Put(modifier,0x18,3u);Put(modifier,0x1C,bone);
}
void __fastcall DetachCaseModel(void* actor,void*,void* locator,unsigned bone){
    Require(actor==player&&locator==caseLocator&&bone==Get<unsigned>(modifier,0x1C),"detach only the old case shell");
    Put(modifier,0x14,0u);
}
void* __fastcall Action(void* object,void*,unsigned type){Require(Index(object)>=0&&type==0,"GetAction thiscall/type");return pickupAction;}
extern int pistolReserve;
void* __fastcall Add(void* target,void*,std::uint32_t ref){Mutating();if(ref==30){Require(target==inventory&&ammoAlive,"native ammo merge ownership");pistolReserve+=Get<int>(ammoItem,0x84);ammoAlive=false;
    bool exists=false;for(int i=0;i<invCount;++i)exists|=invRefs[i]==32;if(!exists)invRefs[invCount++]=32;
    SyncInventory();return ammoStack;}Require(target==inventory&&ref>=1&&ref<=5,"AddItem ABI/current instance");++adds;bool contains=false;for(int i=0;i<invCount;++i)contains=contains||invRefs[i]==ref;if(!contains)invRefs[invCount++]=ref;Put(objects[ref-1],0x58,std::uint32_t(7));SyncInventory();if(foreignAfterAdd&&ref>=4){Put(objects[ref-1],0x58,std::uint32_t(99));return nullptr;}return failAdd?nullptr:objects[ref-1];}
void __fastcall Remove(void*,void*,std::uint32_t ref){Mutating();RemoveInventory(ref);}
std::uint32_t Attach(int hand,void* actor,std::uint32_t ref){Mutating();Require(actor==player&&ref>=1&&ref<=5,"Attach thiscall/ref");++attachments;if(failAttach)return 0;const auto off=hand?0x348u:0x2C8u;Put(player,off+0x60,ref);Put(player,off+0x64,std::uint8_t(1));Put(objects[ref-1],0x58,std::uint32_t(7));poses[ref-1]=geometry.wristWorld[hand];if(failPeerVerification&&ref==4)Put(objects[4],0x4C,1);return 0;}
std::uint32_t __fastcall AttachR(void* actor,void*,std::uint32_t ref){return Attach(1,actor,ref);}
std::uint32_t __fastcall AttachL(void* actor,void*,std::uint32_t ref){return Attach(0,actor,ref);}
unsigned canonicalGripQueries=0;
void __fastcall CanonicalMainGrip(void* object,void*,float* basis,float* position,unsigned bone){
    Require(object==objects[0]&&bone==31,"left trigger normalization requests canonical right-hand marker");
    ++canonicalGripQueries;const float axes[9]{0,0,1,0,1,0,1,0,0};std::memcpy(basis,axes,sizeof(axes));
    position[0]=-4;position[1]=3;position[2]=-12;
}
void Slip(int hand,void* actor){Mutating();Require(actor==player,"Slip ABI");++slips;if(failSlip)return;const auto off=hand?0x348u:0x2C8u;const auto ref=Get<std::uint32_t>(player,off+0x60);if(ref)poses[ref-1].position[0]=999;Put(player,off+0x60,std::uint32_t(0));Put(player,off+0x64,std::uint8_t(0));}
void __fastcall SlipR(void* actor,void*){Slip(1,actor);}
void __fastcall SlipL(void* actor,void*){Slip(0,actor);}
std::vector<std::pair<int,std::uint32_t>> inventoryActions;
unsigned char inventoryActionManager[16]{},inventoryAction[8]{},inventoryActionQueue[0x28]{},inventoryActionFree[0x20]{};
unsigned QueuedInventoryActions(){
    const auto allocated=Get<unsigned>(inventoryActionQueue,0x14);
    const auto freed=Get<std::uintptr_t>(inventoryActionQueue,0x24)?Get<unsigned>(inventoryActionFree,0x14):0;
    Require(freed<=allocated,"native LINKREFTAB cannot free more slots than it allocated");return allocated-freed;
}
void __fastcall InventoryAction(void* actor,void*,int id,std::uint32_t ref){
    Mutating();Require(actor==player&&id>=5&&id<=8,"native per-hand inventory action ABI");
    Require(!Get<std::uintptr_t>(inventoryActionManager,4)&&!QueuedInventoryActions(),"only one authored clip may be current or waiting for native dispatch");
    inventoryActions.emplace_back(id,ref);Put(inventoryAction,4,id);
    Pointer(player,0x17C,inventoryActionManager);Pointer(inventoryActionManager,8,player);Pointer(inventoryActionManager,0xC,inventoryActionQueue);
    if(Get<std::uintptr_t>(inventoryActionQueue,0x24)&&Get<unsigned>(inventoryActionFree,0x14))
        Put(inventoryActionFree,0x14,Get<unsigned>(inventoryActionFree,0x14)-1);
    else Put(inventoryActionQueue,0x14,Get<unsigned>(inventoryActionQueue,0x14)+1);
    Put(inventoryActionQueue,0x18,3u);
    // Actual ZLnkActionQueue::Execute only appends. The current pointer stays
    // null until its later Update/DispatchNextAction, sometimes several ticks.
}
void DispatchInventoryAction(){
    Require(QueuedInventoryActions()==1&&!Get<std::uintptr_t>(inventoryActionManager,4),"one queued native action awaits dispatch");
    const auto [id,ref]=inventoryActions.back();const int hand=(id-5)&1;
    if(id<=6)Require(Get<std::uint32_t>(player,hand?0x3A8:0x328)&&Get<unsigned char>(player,hand?0x3AC:0x32C),
        "native ZActionPutItem::Execute asserts if a preview or transfer detached its source");
    else Require(ref,"draw has exact queued reference");
    Pointer(inventoryActionManager,4,inventoryAction);
}
void CompleteInventoryActions(){
    if(!Get<std::uintptr_t>(inventoryActionManager,4))DispatchInventoryAction();
    Require(!inventoryActions.empty()&&Get<std::uintptr_t>(inventoryActionManager,4),"one native action awaits completion");
    const auto [id,ref]=inventoryActions.back();const int hand=(id-5)&1;
        if(id<=6){const auto held=Get<std::uint32_t>(player,hand?0x3A8:0x328);Require(held,"put action has a held source");Put(objects[held-1],0x4C,2);Slip(hand,player);}
        else {Put(objects[ref-1],0x4C,1);Attach(hand,player,ref);}
    Pointer(inventoryActionManager,4,nullptr);
    Pointer(inventoryActionQueue,0x24,inventoryActionFree);Put(inventoryActionFree,0x18,1u);
    Put(inventoryActionFree,0x14,Get<unsigned>(inventoryActionFree,0x14)+1);
    // Real RemoveAction recycles the LINKREFTAB slot; it clears neither its
    // allocated count nor the player's persistent dispatcher/queue pointers.
}
bool __fastcall SetState(void* object,void*,int state,void* com){Mutating();Require((Index(object)>=0||object==ammoItem)&&!com&&(state==1||state==2),"SetState ABI");++states;if(failState)return false;Put(object,0x4C,state);return true;}
bool __fastcall WeaponState(void* object,void* unused,int state,void* com){++weaponStates;return SetState(object,unused,state,com);}
bool __fastcall MineState(void* object,void* unused,int state,void* com){Require(Type(object)==ItemPolicy::Bomb,"mine override dispatched for another native type");return WeaponState(object,unused,state,com);}
bool __fastcall CanDrop(void* actor,void*,void* object){Require(actor==player&&Index(object)>=0,"CanDropItem thiscall/item");return !cannotDrop;}
void __fastcall Drop(void* actor,void*,void* object,bool rigid,bool silent){Mutating();Require(actor==player&&Index(object)>=0&&rigid==!expectPlacement&&!silent,"PerformDrop bool ABI: wall placement has no falling rigid body");++drops;Require(poses[Index(object)].position[0]!=999,"drop lost captured VR item transform after native detach");Put(object,0x58,std::uint32_t(0));Put(object,0x4C,1);RemoveInventory(static_cast<std::uint32_t>(Index(object)+1));
    if(dropDelay)Sleep(dropDelay);
    // Real 51E7A0 sweeps from the actor centre and replaces both rotation and
    // position, even when the pre-detach wrist was already above a tabletop.
    poses[Index(object)]=Pose(5);poses[Index(object)].position[1]=70;
    physicalPoses[Index(object)]=poses[Index(object)];
    if(rigid){Pointer(physics,0,image+0x381D24);Pointer(physics,0x24,object);
        Pointer(physics,0x38,particles);Put(physics,0x44,5);Put(physics,0xE8,static_cast<unsigned char>(3));}
}
void __fastcall RegisterMine(void* actor,void*,void* object){Mutating();Require(actor==player&&Type(object)==ItemPolicy::Bomb,"native mine registration ABI");
    if(registrationNoOp)return;
    const auto count=Get<unsigned>(player,0x12B8);Require(count<3,"native mine list capacity");
    for(unsigned i=0;i<count;++i)Require(Get<std::uintptr_t>(player,0x12BC+4*i)!=reinterpret_cast<std::uintptr_t>(object),"mine appended twice");
    Pointer(player,0x12BC+count*4,object);Put(player,0x12B8,count+1);++mineRegistrations;
    if(consumeMineOnRegister)missingMine=true;
}
SceneAmmoBridge::Offered ammoOfferResult=SceneAmmoBridge::Offered::Refused;
int expectedOfferRounds=12;
SceneAmmoBridge::Offered __cdecl OfferAmmo(std::uint32_t who,std::uint32_t ref,std::uint32_t object,int rounds,unsigned hand){
    Require(who==reinterpret_cast<std::uintptr_t>(player)&&ref==1&&object==reinterpret_cast<std::uintptr_t>(objects[0])&&
        rounds==expectedOfferRounds&&hand==0,"physical pickup retains the exact scene receipt");return ammoOfferResult;
}
void Run();
void __fastcall BombPlaced(void* control,void*,void* mine){
    Require(control==levelControl&&mine==objects[1]&&Type(mine)==8,"OnBombPlaced live native mine/control ABI");++bombPlacedNotifications;
    if(replaceControlOnBomb)Pointer(data,0xA48,replacementControl);
    if(replaceSceneOnBomb)Pointer(engine,0x90,physics);
    if(reenterOnBomb){const auto before=callbacks;Run();Require(callbacks==before,"mission callback reentered the item adapter");}
}
void __fastcall HitmanPlaced(void* control,void*){
    Require(control==(replaceControlOnBomb?replacementControl:levelControl),"OnHitmanPlacedBomb used stale cached mission control");++hitmanPlacedNotifications;
}
void __fastcall UnregisterMine(void* actor,void*,void* object){Mutating();Require(actor==player,"native mine removal ABI");
    const auto count=Get<unsigned>(player,0x12B8);Require(count<=3,"bounded mine removal");
    for(unsigned i=0;i<count;++i)if(Get<std::uintptr_t>(player,0x12BC+4*i)==reinterpret_cast<std::uintptr_t>(object)){
        Put(player,0x12BC+4*i,Get<std::uintptr_t>(player,0x12BC+4*(count-1)));Put(player,0x12B8,count-1);++mineRemovals;return;}
}
void __fastcall Detonate(void* actor,void*){
    Mutating();Require(actor==player&&Get<unsigned>(player,0x12B8)==1,"native detonation uses registered player mines");
    ++detonatorUses;Put(player,0x12B8,0u);
}
bool __fastcall Surface(void* root,void*,void* query,int tree,int mask,int material,bool statics,bool dynamics){
    Require((root==baseGeom||root==actorRoot)&&tree==0&&mask==0x16&&material==-1&&statics&&dynamics,"native COLI thiscall/filter ABI");++surfaceQueries;
    Require(Get<float>(query,0x24)==1&&Get<unsigned char>(query,0x64)==1,"bounded COLI initializer");
    if(horizontalSurface){const float direction=Get<float>(query,0x10);
        if(direction>=0)return false;const float fraction=(tabletopHeight-Get<float>(query,4))/direction;
        if(fraction<0||fraction>1)return false;
        Put(query,0x3C,20u);Put(query,0x24,fraction);
        for(unsigned a=0;a<3;++a)Put(query,0x18+4*a,Get<float>(query,4*a)+Get<float>(query,0xC+4*a)*fraction);
        return true;
    }
    if(!surfaceHit||Get<float>(query,0x14)<=0)return false;
    if(diagonalSurface&&(Get<float>(query,0xC)<=.001f||Get<float>(query,0x10)<=.001f))return false;
    Put(query,0x3C,surfaceRef);Put(query,0x24,surfaceFraction);
    if(captiveWallSweep){
        const float start=Get<float>(query,8),captiveZ=7.f;
        const float crossing=(captiveZ-start)/Get<float>(query,0x14);
        const bool captiveFirst=start<captiveZ&&
            std::abs(Get<float>(query,0)+crossing*Get<float>(query,0xC))<25.f;
        const float fraction=((captiveFirst?captiveZ:wallAfterCaptiveZ)-start)/Get<float>(query,0x14);
        if(fraction<0||fraction>1)return false;
        Put(query,0x3C,captiveFirst?40u:20u);Put(query,0x24,fraction);
    }
    if(tableClutterSweep){
        const float start=Get<float>(query,8);
        const bool bottle=start<20;
        if(!bottle&&!wallBehindClutter)return false;
        const float fraction=((bottle?20.f:75.f)-start)/Get<float>(query,0x14);
        if(fraction<0||fraction>1)return false;
        Put(query,0x3C,bottle?3u:20u);Put(query,0x24,fraction);
    }
    if(ownMineOcclusion&&Get<float>(query,8)<=geometry.pickupWorld[1].position[2]+.2f){
        Put(query,0x3C,2u);Put(query,0x24,.01f);
    }
    for(unsigned a=0;a<3;++a)Put(query,0x18+4*a,Get<float>(query,4*a)+Get<float>(query,0xC+4*a)*Get<float>(query,0x24));
    return true;
}
void __fastcall Normal(void*,void*,float* out){out[0]=out[1]=0;out[2]=exitingSurface?1.f:-1.f;if(horizontalSurface){out[1]=1;out[2]=0;}}
void __fastcall WorldNormal(void* object,void*,float*){
    Require(object==wall||(tableClutterSweep&&object==objects[2]),"collision normal transformed by hit geometry, not player");
}
void __fastcall Velocity(void* body,void*,const void* value){Mutating();Require(body==physics&&value,"SetVelocity ABI");
    lastVerticalDisplacement=Get<float>(const_cast<void*>(value),0x58)-Get<float>(const_cast<void*>(value),0x4C);
    float distance=0;for(int a=0;a<3;++a){const float d=Get<float>(const_cast<void*>(value),0x54+4*a)-Get<float>(const_cast<void*>(value),0x48+4*a);distance+=d*d;}
    Require(std::isfinite(distance),"native previous/current point displacement");
    if(distance>0){std::memcpy(lastImpulseBasis,static_cast<const unsigned char*>(value)+0x24,sizeof(lastImpulseBasis));++velocities;}
    else ++zeroVelocities;
}
void __fastcall CheckCarrier(void*,void*){}
void __fastcall ResetBody(void* body,void*){
    Mutating();Require(body==physics,"native rigid-body reset thiscall ABI");
    const int index=Index(reinterpret_cast<void*>(Get<std::uintptr_t>(physics,0x24)));
    Require(index>=0&&!Get<std::uint32_t>(objects[index],0x58),"reset affects only the exact released world body");
    physicalPoses[index]=poses[index];++bodyResets;
    if(flattenDeferredRoot){const auto reset=Pose(0);std::memcpy(poses[index].basis,reset.basis,sizeof(reset.basis));}
}
void __fastcall GetParticle(void* system,void*,int index,float* value){Require(system==physics+0x34&&index>=1&&index<=4,"native CPS getter ABI");std::memcpy(value,particles+index*0x34+0xC,12);}
void __fastcall SetParticle(void* system,void*,int index,const float* value){Mutating();Require(system==physics+0x34&&index>=1&&index<=4,"native CPS setter ABI");std::memcpy(particles+index*0x34+0xC,value,12);}
void __fastcall CompleteItemPickup(void* hero,void*,void* object){
    Require(hero==player&&Index(object)>=0&&Get<unsigned>(object,0x58)==7u,"native item completion gets the owned exact item and player");
    ++itemCompletions;if(Type(object)==ItemPolicy::Darts)++dartNotifications;
    if(consumeOnCompletion){RemoveInventory(unsigned(Index(object)+1));deleted[Index(object)]=true;}
}
void __fastcall Notify(void* control,void*,void* item){Mutating();Require(control==levelControl&&Index(item)>=0,"mission pickup callback ABI");++pickupNotifications;
    if(replaceSceneOnPickup)Pointer(engine,0x90,physics);if(deleteOnPickup)deleted[Index(item)]=true;}
void Frame(const Context& context,Command& command,void*){Require(GetCurrentThreadId()==nativeThread,"callback native thread");++callbacks;last=context;command=requested;if(captureWire)nativeWire=UpdateWireVisual(context,wantWire);if(captureDisplay){displayValid=ReadDisplayItem(context,0,displayItem);wchar_t name[64]{};Require(ReadItemName(context,1,name)&&!std::wcscmp(name,L"Silverballer"),"pickup caption reads the native item catalogue on the game thread");}
    if(outlineRef)outlineValid=ReadOutline(outlineRef,outlineItem);
    if(captureHolster)for(unsigned h=0;h<2;++h)ReadHolsterName(context,h,holsterCaption[h]);
    if(captureSweep){const float a[]{0,140,0},b[]{0,140,100};sweepValid=SweepPDA(context,a,b,sweepHit,sweepFraction,sweepNormal);}
    if(swapRoot){Pointer(engine,0x90,physics);swapRoot=false;}}
void Commit(std::uint64_t id,bool value,void*){Require(id==requested.id&&GetCurrentThreadId()==nativeThread,"commit identity/thread");++acks;accepted=value;haveAcknowledgedHands=ReadCommittedHands(id,acknowledgedHands);if(!value)Require(!haveAcknowledgedHands,"rejected command published stale hand result");requested={};}
void Run(){for(int hand=0;hand<2;++hand){const auto off=hand?0x348u:0x2C8u;const auto ref=Get<std::uint32_t>(player,off+0x60);if(ref&&!staleAttachedRoot)poses[ref-1]=geometry.wristWorld[hand];}Put(sys,0x48,++currentFrame);InteractionGame::Tick(reinterpret_cast<std::uintptr_t>(player),Frame,Commit,nullptr,&geometry);}
void Request(Kind kind,int hand,std::uint32_t ref,std::uint64_t id){requested={kind,id,last.generation,reinterpret_cast<std::uintptr_t>(player),ref,{last.hand[0].ref,last.hand[1].ref},hand};}
DWORD WINAPI Worker(void*){const auto old=callbacks;InteractionGame::Tick(reinterpret_cast<std::uintptr_t>(player),Frame,Commit,nullptr,&geometry);Require(callbacks==old,"foreign thread entered adapter");return 0;}
Transform Pose(float x){Transform pose{};const float basis[]{0,0,1,0,1,0,1,0,0};std::memcpy(pose.basis,basis,36);pose.position[0]=x;pose.position[1]=100;pose.valid=true;return pose;}
void Object(unsigned char* object,std::uintptr_t table,std::uintptr_t idRoutine,std::uint32_t id){Pointer(object,0,image+table);Pointer(object,4,baseGeom);Id(idRoutine,id);Pointer(image+table,0x34,image+idRoutine);Pointer(image+table,0x100,image+0xE6FC0);Pointer(image+table,0x284,image+0x10EF60);Pointer(image+table,0x25C,image+0x114000);Pointer(image+table,0x250,image+0x111210);Pointer(image+table,0x254,image+0x111220);Pointer(image+table,0x9C,image+0xEA7F0);}
int pistolCapacity=7,pistolReserve=20;bool refuseReserve=false;
int __fastcall Capacity(void* item,void*){Require(Index(item)>=0,"capacity object");return pistolCapacity;}
int __fastcall Reserve(void* actor,void*,void* item){Require(actor==player&&Index(item)>=0,"reserve ownership");return pistolReserve;}
void __fastcall SetReserve(void* actor,void*,void* item,int count){Mutating();Require(actor==player&&Index(item)>=0,"reserve setter ownership");if(!refuseReserve)pistolReserve=count;}
void __fastcall Count(void* item,void*,int count){Mutating();Require(Index(item)>=0,"count setter ABI");Put(item,0x94,count);}
void __fastcall Owner(void* item,void*,std::uint32_t owner,void* root,bool notify,bool flag){
    Mutating();Require(Index(item)>=0&&!owner&&root==Get<void*>(engine,0x90)&&!notify&&!flag,"native unowner ABI");Put(item,0x58,owner);
}
void* __fastcall PhysicalTemplate(void* actor,void*,void* aggregate){
    Require(actor==player&&aggregate==templates[0]&&Get<int>(aggregate,0x160)==3,"aggregate template mapping ABI");return templates[3];
}
void* __fastcall Factory(void* templ,void*,void* scene,std::uint32_t group,bool npc,bool visible){
    if(templ==ammoTemplate){Require(scene==Get<void*>(engine,0x90)&&group==0x4954454D&&!npc&&!visible,"ammo factory destination ABI");ammoAlive=true;Put(ammoItem,0x58,0u);return ammoItem;}
    Mutating();Require(templ==templates[3]&&scene==Get<void*>(engine,0x90)&&group==0x4954454D&&!npc&&!visible,"native independent factory ABI");
    if(++factoryCalls==failFactoryCall)return nullptr;
    for(int i=0;i<2;++i)if(!freshAlive[i]){
        const int index=i+3;std::memset(objects[index],0,sizeof(objects[index]));
        Object(objects[index],0x3985CC,0x340210,0x110);Pointer(image+0x3985CC,0x25C,image+0x114C70);
        Pointer(image+0x3985CC,0x2EC,image+0x10FAE0);Put(objects[index],0x50,std::uint32_t(14));
        Put(objects[index],0x4C,2);poses[index]=Pose(10);freshAlive[i]=true;return objects[index];
    }
    return nullptr;
}
void __fastcall AmmoCount(void* object,void*,int n){Require(object==ammoItem&&n>=0,"native ammunition count ABI");Put(object,0x84,n);}
void __fastcall DeleteItem(void* object,void*){
    Mutating();if(object==ammoItem){ammoAlive=false;return;}
    const auto i=Index(object);Require(i>=0,"native duplicate delete exact object");
    for(int n=0;n<invCount;++n)Require(invRefs[n]!=unsigned(i+1),"duplicate removed before native destruction");
    deleted[i]=true;++convertedDeletes;
}
void __fastcall Destroy(void* object,void*){
    Mutating();const int index=Index(object);Require(index>=3&&index<5&&freshAlive[index-3]&&!Get<std::uint32_t>(object,0x58),"only fresh unowned clone destroyed");
    for(int i=0;i<invCount;++i)Require(invRefs[i]!=std::uint32_t(index+1),"destroyed inventory entry");freshAlive[index-3]=false;++destroyCalls;
}
}
int main(){
    Require(!CompressedReferenceInPool(0x4337FF00,0x31B0),"16864 dump coordinate cannot be dereferenced as a locator REF");
    Require(CompressedReferenceInPool(0x40000000u+(0x31B0u-1)*0x70u,0x31B0)&&
        !CompressedReferenceInPool(0x40000000u+0x31B0u*0x70u,0x31B0)&&CompressedReferenceInPool(0x20C3,0),
        "compressed REF bounds preserve the last valid locator and the ordinary REF path");
    nativeThread=GetCurrentThreadId();image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));Require(image,"image allocation");
    const auto exe=reinterpret_cast<std::uintptr_t>(image);Require(!InteractionGame::Install(exe),"empty/bad signatures accepted");
    Prefix(0xE5BE0,"a1c0a08b0085c07501cc8b442404");Prefix(0xE5BC0,"a1c0a08b0085c07501cc51");Prefix(0xE6990,"8b4904e9a8cbf4ff");Prefix(0xE69A0,"8b4904e998d1f4ff");
    Prefix(0x24C590,"568bf18b06ff90bc02000085c07423");
    Prefix(0xE77C0,"a1c0a08b0085c0568bf1");Prefix(0x5EE90,"64a1000000006aff");Prefix(0x33FC0,"8b54240483ec1855568bf1");
    Prefix(0xE5E40,"8b4904e9e8b5f4ff");Prefix(0x10FAE0,"568bf18b06ff90f002000085c07413");
    Prefix(0x1FD990,"a120088200538bd98b88b80000008a81");Prefix(0x1FDAA0,"538b5c240c85db578bf97d0233db568b");
    Prefix(0x2D1350,"8b442404898194000000c20400cccccc");Prefix(0x10FA20,"568bf18b465085c074248b06ff90e402");
    Prefix(0x1A0BC0,"8b44240483ec30565750e81150f4ff");
    Prefix(0x11B940,"8b442408535657508bf1");Prefix(0x174E90,"a12008820083ec30568bf18b880c0b0000");
    Prefix(0x11C130,"81c1c80200008b01ff600c");
    Prefix(0x2186E0,"568b74240885f60f84b80000008b06");
    Prefix(0xEA7F0,"e9abc1ffff");
    Prefix(0x317C0,"6683795e007421a1c0a08b00");Prefix(0xEA890,"a184299700c3");
    Prefix(0xE6FC0,"83ec08578bf98b4f04e8e2a4f4ff84c0");Prefix(0x10EF60,"8b0168e0277700ff900001000085c0");Prefix(0x111210,"8b01ffa054020000");Prefix(0x111220,"578bf98b4f04f7413c00002000");Prefix(0x1113E0,"83ec08538b5c2410568bf18b46583bc3");
    Prefix(0x114000,"64a1000000006aff683bfe720050");Prefix(0x2006F0,"538b5c24085657538bf1e8e154eeff");Prefix(0x200760,"538b5c24085657538bf1e87154eeff");
    Prefix(0x114C70,"568bf18b464c578b7c240c3bf80f841c010000");Prefix(0x1EC270,"8b44240450e866c4020083c40483f82674");
    Prefix(0x24AAD0,"56578b7c240c83ff028bf18b4e04751c6a01");
    Prefix(0xFD330,"8b41048b503cc1ea0af6d283ec50f6c2");Prefix(0xF5780,"83ec18568bf1578d7e40578d564c8d4c");
    Prefix(0xE6950,"8b4904e9c8b0f4ff");Prefix(0x1FFBF0,"568b74240885f6578bf974418b068bce");
    Prefix(0x1FDAF0,"56578b7c240c85ff8bf1744f8b078bcf");Prefix(0x1FC340,"83ec64558be98b4500896c2404ff90940300");Prefix(0x1FC5C0,"8b81b812000085c08d91b81200007654");
    Prefix(0x16D880,"83ec14558be9d9452056d81d74297500c744");
    Prefix(0x16DB80,"8b4424048b49046bc0348d44080c8b4c2408");Prefix(0x16DBB0,"8b4424048b49046bc034d9440810d9440814");
    Prefix(0x11C490,"8bc18b90480300008d884803000050ff");Prefix(0x11C4B0,"8bc18b90c80200008d88c802000050ff");Prefix(0x11E7A0,"b870c90000e8769e200053568bb4247c");
    Prefix(0x1C5400,"51558b6c240c5657558bf9e8d007f2ff");Prefix(0x1C5780,"83ec0c538b5c241457538bf9e84f04f2");Prefix(0x174340,"83ec28535556578b7c243c8bd98d4754");Prefix(0x6F0F0,"b800300000e826952b00538bd90fb74310");
    Prefix(0x1743F0,"81ec800000005355578bf98b4f246800007a44");
    Prefix(0x174D30,"568bf1d946788b4e74d9467c8d4668d9c9");
    Prefix(0x1EC630,"568bf18b4c24088b01ff900003000083f803");
    Prefix(0x114100,"8b15200882008b82b80000008b90900000008954");
    Prefix(0x1139D0,"56578bf98b07ff90540200008b0d200882008b89");
    Prefix(0x2505E0,"568bf18b0657ff907402000085c07501cc");
    Prefix(0xE5D20,"568bf185f6743a8b4e04e811c9f4ff85c07410");
    Prefix(0x10EDD0,"568bf1807e78ff");Prefix(0x307DC0,"8b442404898184000000c20400");
    Prefix(0x1FB720,"53568b74240c85f68bd90f841b010000");
    Require(InteractionGame::Install(exe),"verified prefix install");Require(InteractionGame::Install(exe),"idempotent install");Require(!InteractionGame::Install(exe+1),"different executable installed");
    Jump(0xE77C0,reinterpret_cast<void*>(&WireSend));Jump(0x5EE90,reinterpret_cast<void*>(&WireSymbol));Jump(0x33FC0,reinterpret_cast<void*>(&WireFlags));
    Jump(0xE5BE0,reinterpret_cast<void*>(&Resolve));Jump(0xE5BC0,reinterpret_cast<void*>(&Ref));Jump(0xE6990,reinterpret_cast<void*>(&Root));Jump(0xE69A0,reinterpret_cast<void*>(&SetRoot));Jump(0x111210,reinterpret_cast<void*>(&Root));
    Jump(0xE6FC0,reinterpret_cast<void*>(&Find));Jump(0x10EF60,reinterpret_cast<void*>(&Action));Jump(0x1C5400,reinterpret_cast<void*>(&Add));Jump(0x1C5780,reinterpret_cast<void*>(&Remove));Jump(0x2006F0,reinterpret_cast<void*>(&AttachR));Jump(0x200760,reinterpret_cast<void*>(&AttachL));
    Jump(0x11C490,reinterpret_cast<void*>(&SlipR));Jump(0x11C4B0,reinterpret_cast<void*>(&SlipL));Jump(0x114000,reinterpret_cast<void*>(&SetState));Jump(0x11E7A0,reinterpret_cast<void*>(&Drop));Jump(0x174340,reinterpret_cast<void*>(&Velocity));
    Jump(0x1743F0,reinterpret_cast<void*>(&CheckCarrier));
    Jump(0x174D30,reinterpret_cast<void*>(&ResetBody));
    Jump(0x114C70,reinterpret_cast<void*>(&WeaponState));Jump(0x1EC270,reinterpret_cast<void*>(&CanDrop));
    Jump(0x10EDD0,reinterpret_cast<void*>(&DeleteItem));Jump(0x307DC0,reinterpret_cast<void*>(&AmmoCount));
    Jump(0x1FB720,reinterpret_cast<void*>(&CompleteItemPickup));
    Jump(0x2186E0,reinterpret_cast<void*>(&Type));
    Jump(0x1FFBF0,reinterpret_cast<void*>(&RegisterMine));Jump(0x1FC5C0,reinterpret_cast<void*>(&UnregisterMine));
    Jump(0x1FC340,reinterpret_cast<void*>(&Detonate));
    Jump(0xFD330,reinterpret_cast<void*>(&Surface));Jump(0xF5780,reinterpret_cast<void*>(&Normal));Jump(0xE6950,reinterpret_cast<void*>(&WorldNormal));
    Jump(0x1EC630,reinterpret_cast<void*>(&PhysicalTemplate));Jump(0x114100,reinterpret_cast<void*>(&Factory));
    Jump(0x10FA20,reinterpret_cast<void*>(&Capacity));Jump(0x1FD990,reinterpret_cast<void*>(&Reserve));Jump(0x1FDAA0,reinterpret_cast<void*>(&SetReserve));
    Jump(0x2D1350,reinterpret_cast<void*>(&Count));Jump(0xE5D20,reinterpret_cast<void*>(&Destroy));
    Jump(0x1113E0,reinterpret_cast<void*>(&Owner));
    Jump(0xE5E40,reinterpret_cast<void*>(&Marker));Jump(0x10FAE0,reinterpret_cast<void*>(&Chamber));
    Jump(0x300100,reinterpret_cast<void*>(&Notify));Object(levelControl,0x3B0000,0x3401A0,0x300);Pointer(image+0x3B0000,0x174,image+0x300100);Pointer(image+0x3B0000,0x178,image+0x300100);Pointer(data,0xA48,levelControl);
    Object(replacementControl,0x3B5000,0x3401F0,0x300);
    Jump(0x300120,reinterpret_cast<void*>(&BombPlaced));Jump(0x300140,reinterpret_cast<void*>(&HitmanPlaced));
    Pointer(image+0x3B0000,0xE8,image+0x300120);Pointer(image+0x3B0000,0x184,image+0x300140);Pointer(image+0x3B5000,0x184,image+0x300140);
    Object(player,0x390E8C,0x340100,0x300);Object(otherPlayer,0x390E8C,0x340100,0x300);
    Object(baseGeom,0x3B3000,0x3401D0,0x400);Pointer(image+0x3B3000,0x264,image+0xFD330);
    Object(wall,0x3B4000,0x3401E0,0x400);
    Pointer(image+0x390E8C,0x4E4,image+0x2006F0);Pointer(image+0x390E8C,0x4E8,image+0x200760);Pointer(image+0x390E8C,0x504,image+0x11C490);Pointer(image+0x390E8C,0x508,image+0x11C4B0);Pointer(image+0x390E8C,0x4B4,image+0x11E7A0);
    for(int i=0;i<3;++i){Object(objects[i],0x3A0000+i*0x1000,0x340110+i*0x10,i==1?0x100:0x110);Object(templates[i],0x3A5000+i*0x1000,0x340160+i*0x10,0x200);Put(objects[i],0x50,std::uint32_t(i+11));Put(objects[i],0x4C,1);Put(templates[i],0x4C,i==2?2:1);Put(templates[i],0x50,i==2?1:0);poses[i]=Pose(10.f+i*5);}
    Object(barrelMarker,0x3B2000,0x3401C0,0x300);Pointer(templates[2],0x14C,barrelMarker);
    Pointer(image+0x3A0000,0x2EC,image+0x10FAE0);Put(objects[0],0x94,3);
    Put(templates[0],0x160,2); // Real custom pistol type, not an unclassified fixture item.
    Pointer(image+0x3A0000,0x25C,image+0x114C70);Pointer(image+0x3A2000,0x25C,image+0x114C70);
    for(auto pair:{std::pair<std::uintptr_t,std::uint32_t>{0x59BF50,0x100},{0x59BF58,0x110},{0x59BF60,0x120},{0x59BF30,0x200}}){Put(image,pair.first,pair.second);Put(image,pair.first+4,std::uint32_t(pair.first==0x59BF58||pair.first==0x59BF60?0xFF0:0xF00));}
    Pointer(player,0x84,modifier);Pointer(player,0x3C8,nearTable);Pointer(data,0xA40,player);Pointer(data,0xA1C,menu);Pointer(menu,4,gui);Pointer(sys,0xB8,engine);Pointer(engine,0x90,baseGeom);Pointer(image,0x42083C,data);Pointer(image,0x420820,sys);Pointer(image,0x4BA0C0,data);Pointer(inventory,0x24,player);SyncInventory();
    cameraControl.Init(image,data,player);
    Pointer(nearTable,4,nearBlock);Pointer(nearTable,8,nearBlock);Put(nearTable,0xC,16);Put(nearTable,0x10,16);Put(nearTable,0x14,3);Put(nearTable,0x18,1);Put(nearBlock,8,3);for(int i=0;i<3;++i)Put(nearBlock,0x10+i*4,std::uint32_t(i+1));
    geometry.bodyWorld=Pose(0);geometry.headWorld=Pose(0);geometry.wristWorld[0]=Pose(10);geometry.wristWorld[1]=Pose(15);InteractionGame::SetEnabled(true);Run();Require(last.supported&&last.candidateCount==3,"native candidate descriptors/postIK geometry");
    {
        const auto savedGeometry=geometry;
        const auto savedWeapon=poses[0];
        const auto score=[&](unsigned hand){
            for(std::size_t i=0;i<last.candidateCount;++i)
                if(last.candidates[i].ref==1)return last.candidates[i].weaponPickupScore[hand];
            return -1.f;
        };
        for(unsigned hand=0;hand<2;++hand){
            geometry.pickupWorld[hand]=Pose(6);
            geometry.pickupWorld[hand].position[2]=-1.8f;
            geometry.pickupWorld[hand].position[1]=228;
            geometry.pickupDirection[hand][1]=-1;
            Run();Require(score(hand)>=0,"standing hand points down at an exact floor firearm");
            geometry.pickupWorld[hand].position[0]=-14;
            Run();Require(score(hand)>=0,"low weapon accepts 20 cm of lateral miss for either hand");
            geometry.pickupWorld[hand].position[0]=-20;
            Run();Require(score(hand)<0,"low weapon rejects targets outside the larger lateral tolerance");
            geometry.pickupWorld[hand].position[0]=6;
            geometry.pickupWorld[hand].position[1]=253;
            Run();Require(score(hand)<0,"the directed cylinder stops at the new hand reach limit");
            geometry.pickupWorld[hand].position[1]=228;
            geometry.pickupDirection[hand][1]=1;
            Run();Require(score(hand)<0,"a nearby firearm behind the directed ray cannot be selected");
            poses[0].position[1]=245;geometry.pickupWorld[hand].position[1]=110;
            Run();Require(score(hand)>=0,"raised firearm uses the tracked ray beyond ordinary grip distance");
            geometry=savedGeometry;poses[0]=savedWeapon;
        }
        Run();
    }
    {
        unsigned char embeddedGeometry[0x80]{};const auto oldType=Get<int>(templates[0],0x160);
        Put(templates[0],0x160,0x28);Pointer(objects[0],4,embeddedGeometry);Put(embeddedGeometry,0x3C,0x200000u);
        const auto offered=[](){for(std::size_t i=0;i<last.candidateCount;++i)if(last.candidates[i].ref==1&&last.candidates[i].pickable)return true;return false;};
        ConfigureBladeRecovery(false);Run();Require(!offered(),"embedded blade cannot bypass disabled extraction with native world owner/state and pickup action");
        ConfigureBladeRecovery(true);Run();Require(offered(),"explicit extraction option restores embedded blade availability");
        ConfigureBladeRecovery(false);Put(embeddedGeometry,0x3C,0u);Run();Require(offered(),"disabled extraction preserves ordinary thrown/dropped world blades");
        Pointer(objects[0],4,baseGeom);Put(templates[0],0x160,oldType);ConfigureBladeRecovery(true);Run();
    }
    outlineRef=3;Run();Require(outlineValid&&outlineItem.ref==3&&outlineItem.object==reinterpret_cast<std::uintptr_t>(objects[2]),
        "pickup outline keeps the exact weapon and its native world transform");
    Put(image,0x5B11E0,0x500u);Put(image,0x5B11E4,0xF00u);
    // Its render root is deliberately readable: exclusion must come from
    // derived actor identity rather than state, distance or a bad pose.
    Object(outlineActor,0x3B7000,0x340250,0x510);Put(outlineActor,0x5E2,std::uint8_t(1));outlineRef=40;Run();
    Require(!outlineValid&&!outlineItem.ref&&!outlineItem.object,"generic action cannot publish an actor mesh as an outline");
    Put(outlineActor,0x5E2,std::uint8_t(0));Run();
    Require(!outlineValid&&!outlineItem.ref,"an actor remains excluded after its state changes to dead");
    outlineRef=3;Run();
    Require(outlineValid&&outlineItem.ref==3,"ordinary item contours remain available after a body hint");outlineRef=0;
    {const float shoulder[]{0,140,0},direction[]{0,0,1};float wrist[]{0,140,100};
        surfaceHit=true;surfaceRef=20;surfaceFraction=.5f;
        Require(ConstrainVisual(reinterpret_cast<std::uintptr_t>(player),shoulder,wrist,direction,0,100)&&std::abs(wrist[2]-46)<.01f,
            "ordinary free wrist stops four centimeters before native level geometry");
        wrist[2]=20;Require(ConstrainVisual(reinterpret_cast<std::uintptr_t>(player),shoulder,wrist,direction,50,100)&&wrist[2]+50<=35.01f,
            "muzzle segment retracts firearm before its barrel crosses the wall");
        wrist[2]=100;Require(!ConstrainVisual(reinterpret_cast<std::uintptr_t>(player),shoulder,wrist,direction,0,100,20)&&wrist[2]==100,
            "dedicated captive envelope is not followed by a second geometry clamp on that NPC");
        surfaceHit=false;wrist[2]=100;Require(!ConstrainVisual(reinterpret_cast<std::uintptr_t>(player),shoulder,wrist,direction,0,100)&&wrist[2]==100,
            "unobstructed tracked wrist is untouched");
        surfaceHit=true;surfaceFraction=NAN;
        Require(!ConstrainVisual(reinterpret_cast<std::uintptr_t>(player),shoulder,wrist,direction,0,100)&&wrist[2]==100,
            "invalid collision snapshot does not snap a hand to bogus geometry");
        surfaceFraction=.5f;HandContact::Hit contact{};const float start[]{0,140,0},end[]{0,140,100};
        Require(TraceHandContact(reinterpret_cast<std::uintptr_t>(player),start,end,contact)&&
            std::abs(contact.point[2]-50)<.001f&&contact.normal[2]<-.99f,"native wrist contact reports actual surface and facing world normal");
        Require(!TraceHandContact(reinterpret_cast<std::uintptr_t>(player),start,end,contact,20),"contact query skips explicitly ignored geometry");
        surfaceRef=0;wrist[2]=100;
        Require(ConstrainVisual(reinterpret_cast<std::uintptr_t>(player),shoulder,wrist,direction,0,100)&&std::abs(wrist[2]-46)<.01f,
            "visual collision also stops at static level triangles without an object ref");
        Require(TraceHandContact(reinterpret_cast<std::uintptr_t>(player),start,end,contact)&&
            std::abs(contact.point[2]-50)<.001f&&contact.normal[2]<-.99f,"level triangles without object refs block the wrist");
        surfaceRef=20;
        exitingSurface=true;Require(!TraceHandContact(reinterpret_cast<std::uintptr_t>(player),start,end,contact),"a wrist starting inside geometry can leave its outward surface");exitingSurface=false;
        surfaceFraction=NAN;Require(!TraceHandContact(reinterpret_cast<std::uintptr_t>(player),start,end,contact),"invalid native contact fraction rejected");
        surfaceFraction=.5f;
        const auto previousLeft=Get<std::uint32_t>(player,0x328),previousRight=Get<std::uint32_t>(player,0x3A8);
        const auto previousLeftActive=Get<unsigned char>(player,0x32C),previousRightActive=Get<unsigned char>(player,0x3AC);
        const auto previousRifleType=Get<int>(templates[2],0x160);
        {
            unsigned char bottle[0x70]{};
            const float size[]{4.f,13.f,4.f};
            const auto base=Get<void*>(objects[2],4);
            Pointer(objects[2],4,bottle);Put(bottle,0x40,size);Put(templates[2],0x160,0x77);
            Put(player,0x328,0u);Put(player,0x3A8,0u);
            tableClutterSweep=true;wrist[2]=100;
            const auto who=reinterpret_cast<std::uintptr_t>(player);
            Require(!ConstrainVisual(who,shoulder,wrist,direction,0,100)&&wrist[2]==100,
                "a loose bottle does not move a rendered wrist");
            Require(TraceHandContact(who,start,end,contact)&&std::abs(contact.point[2]-20)<.001f,
                "a loose bottle still participates in unfiltered physical queries");
            wallBehindClutter=true;
            Require(ConstrainVisual(who,shoulder,wrist,direction,0,100)&&std::abs(wrist[2]-71)<.001f,
                "the same visual sweep still stops at a wall behind the bottle");
            tableClutterSweep=wallBehindClutter=false;Pointer(objects[2],4,base);
        }
        Put(player,0x32C,std::uint8_t(1));Put(player,0x3AC,std::uint8_t(1));Put(templates[2],0x160,4);
        for(int owner=0;owner<2;++owner){
            Put(player,owner?0x3A8:0x328,3u);Put(player,owner?0x328:0x3A8,1u);Run();
            Require(last.hand[owner].twoHanded&&last.hand[1-owner].weapon,"contact fixture holds an actual rifle and an independent pistol");
            for(int hand=0;hand<2;++hand){float position[]{0,140,0},basis[]{0,0,1,0,1,0,1,0,0},aim[]{0,0,1},up[]{0,1,0};
                const auto beforeQueries=surfaceQueries;
                Require(ConstrainHandContact(reinterpret_cast<std::uintptr_t>(player),hand,position,basis,aim,up,hand==owner?75.f:30.f,100,GetTickCount())&&surfaceQueries>beforeQueries,
                    "long guns and independent opposite-hand pistols both execute native wall contacts");
            }
        }
        {
            const auto who=reinterpret_cast<std::uintptr_t>(player);
            float position[]{0,140,0},basis[]{0,0,1,0,1,0,1,0,0},aim[]{0,0,1},up[]{0,1,0},pitch=0;
            captiveWallSweep=true;wallAfterCaptiveZ=1000;
            Require(ConstrainHandContact(who,1,position,basis,aim,up,30,100,GetTickCount(),&pitch,nullptr,40)&&
                aim[2]==1&&position[2]<-23.f&&pitch==0,"the gun retracts at the held NPC with its aim unchanged");
            position[0]=45.f;position[2]=0;
            Require(!ConstrainHandContact(who,1,position,basis,aim,up,30,100,GetTickCount()+200,&pitch,nullptr,40)&&
                position[0]==45.f&&position[2]==0&&pitch==0,"moving naturally around the captive clears the barrel");
            wallAfterCaptiveZ=22;
            Require(ConstrainHandContact(who,1,position,basis,aim,up,30,100,GetTickCount()+216,&pitch,nullptr,40)&&
                pitch==0&&aim[2]==1&&position[2]<0,"a level wall retracts the barrel beside the captive without tipping it");
            captiveWallSweep=false;
        }
        Put(player,0x328,previousLeft);Put(player,0x3A8,previousRight);
        Put(player,0x32C,previousLeftActive);Put(player,0x3AC,previousRightActive);Put(templates[2],0x160,previousRifleType);Run();
        surfaceHit=false;surfaceFraction=.5f;
    }
    captureSweep=true;surfaceHit=true;Run();
    Require(sweepValid&&sweepHit&&std::fabs(sweepFraction-.5f)<.001f&&sweepNormal[2]<-.99f,"PDA swept collision uses native world normal and original segment fraction");
    surfaceHit=false;Run();Require(sweepValid&&!sweepHit,"PDA distinguishes an empty sweep from unavailable collision data");
    surfaceHit=true;surfaceFraction=NAN;Run();Require(!sweepValid,"PDA rejects malformed native collision results");
    surfaceHit=false;surfaceFraction=.5f;captureSweep=false;
    {const float a[]{0,140,0},b[]{0,140,100};Require(!SweepPDA(last,a,b,sweepHit,sweepFraction,sweepNormal),"PDA native sweeps are restricted to the game-thread callback");}
    Require(last.candidates[2].extended&&!last.candidates[2].gripSockets&&last.candidates[2].grabEnd[2]==120,
        "floor rifle uses its native pickup extent without invented handle/fore-end sockets");
    Object(sceneRoot,0x3C0000,0x3401B0,0x410);Object(sceneGroup,0x3C0000,0x3401B0,0x410);
    Put(image,0x572984,std::uint32_t(0x10));Put(image,0x572988,std::uint32_t(0x10));
    Pointer(data,0xC,locatorPool);Pointer(locatorPool,0xC,locators);
    Pointer(sceneRoot,0x3C,locators[0]);Pointer(sceneGroup,0x3C,locators[2]);
    Pointer(locators[0],0x60,objects[0]);Put(locators[0],0x5E,std::uint16_t(2));
    Pointer(locators[1],0x60,sceneGroup);
    Pointer(locators[2],0x60,objects[1]);Put(locators[2],0x5E,std::uint16_t(4));
    Pointer(locators[3],0x60,objects[2]);Put(locators[3],0x5E,std::uint16_t(3));
    Pointer(player,0x3C8,nullptr);Pointer(engine,0x90,sceneRoot);Run();
    for(unsigned i=0;i<64&&last.candidateCount!=3;++i)Run();
    Require(last.supported&&last.candidateCount==3,"empty actor REFTAB still discovers nested scene items through compressed locator links; cycles bounded");
    {
        std::vector<unsigned char> large(3000*0x70);
        for(unsigned i=0;i<3000;++i){Pointer(large.data()+i*0x70,0x60,objects[0]);Put(large.data()+i*0x70,0x5E,std::uint16_t(i==2999?0:i+2));}
        Pointer(locatorPool,0xC,large.data());Pointer(sceneRoot,0x3C,large.data());
        Run();Require(Snapshot().sceneScanActive&&Snapshot().sceneScanLastSteps<=128&&last.candidateCount==0,
            "large scene scan yields before exposing an incomplete snapshot");
        for(unsigned i=0;i<1000&&Snapshot().sceneScanActive;++i)Run();
        Require(!Snapshot().sceneScanActive&&Snapshot().sceneScanItems==1&&last.candidateCount==1,
            "incremental native scan completes and deduplicates exact scene items");
        Pointer(locatorPool,0xC,locators);Pointer(sceneRoot,0x3C,locators[0]);Run();
        for(unsigned i=0;i<64&&last.candidateCount!=3;++i)Run();
        Require(last.candidateCount==3,"locator pool change invalidates partial and published scene caches");
    }
    Request(Kind::Pickup,0,1,900);Run();Require(accepted,"grip transaction accepts scene item absent from native nearTable");Run();
    Require(Get<unsigned char>(objects[0],0x98)==1,"left-only pickup initializes a loaded weapon's native chamber flag");
    Pointer(image+0x3A0000,0x2F0,image+0x10FA00);
    const auto readOnlyAdds=adds,readOnlyStates=states;captureDisplay=true;Run();captureDisplay=false;
    Require(displayValid&&displayItem.type==2&&displayItem.ammo==3&&displayItem.reserve==20&&
        !std::wcscmp(displayItem.name,L"Silverballer")&&adds==readOnlyAdds&&states==readOnlyStates,"display reads exact held weapon name, loaded rounds and native reserve without mutations");
    wchar_t outsideName[64]{};Require(!ReadItemName(last,1,outsideName),"pickup captions reject reads outside the native tick");
    DisplayItem outsideDisplay{};Require(!ReadDisplayItem(last,0,outsideDisplay),"display rejects calls outside native game tick");
    Request(Kind::Drop,0,1,901);Run();Require(accepted,"scene-picked item follows exact native drop");
    // Native bone32 normally contains an additional L Hand Attacher offset.
    // A VR left-hand pickup must register the SAME trigger marker as bone31.
    Put(templates[0],0x160,6);Put(templates[0],0x4C,2);Put(templates[0],0x50,1);
    Put(player,0x330,std::uint32_t(32));Put(modifier,0x14,unsigned(1));
    Put(modifier,0x18,std::uint32_t(1));Put(modifier,0x1C,std::uint32_t(32));
    const auto wrong=Pose(10);std::memcpy(modifier+0x20,wrong.basis,36);std::memcpy(modifier+0x44,wrong.position,12);
    Jump(0x111760,reinterpret_cast<void*>(&CanonicalMainGrip));Pointer(image+0x3A0000,0x26C,image+0x111760);
    Run();Request(Kind::Pickup,0,1,902);Run();Require(accepted&&canonicalGripQueries==1,"left long-gun pickup normalizes native attachment once on the game thread");
    Require(Get<unsigned>(modifier,0x18)==1&&Get<unsigned>(modifier,0x1C)==32&&Get<float>(modifier,0x44)==-4&&Get<float>(modifier,0x4C)==-12,
        "canonical trigger normalization preserves left owner/bone and replaces only model-local attachment transform");
    Run();Request(Kind::Drop,0,1,903);Run();Require(accepted,"normalized left long gun retains native drop lifecycle");
    Put(modifier,0x14,unsigned(0));Put(image+0x3A0000,0x26C,std::uintptr_t(0));Put(templates[0],0x160,2);Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    adds=attachments=slips=drops=states=velocities=pickupNotifications=weaponStates=0;
    Pointer(engine,0x90,baseGeom);Pointer(player,0x3C8,nearTable);Run();
    Pointer(player,0x6C,actorModel);Pointer(actorModel,0xC,actorLookup);Pointer(actorModel,0x294,actorBones);Put(actorModel,0x1FC,4);
    actorLookup[5]=1;actorLookup[17]=2;actorLookup[23]=3;
    for(unsigned i=0;i<4;++i){const auto pose=Pose(float(i*10));std::memcpy(actorBones+i*0x30,pose.basis,36);std::memcpy(actorBones+i*0x30+0x24,pose.position,12);}
    Put(sys,0x48,++currentFrame);InteractionGame::Tick(reinterpret_cast<std::uintptr_t>(player),Frame,Commit,nullptr);
    Require(last.supported&&last.wristWorld[0].position[0]==20&&last.wristWorld[1].position[0]==30,
        "native fallback copies cumulative Model bones with actor world without primitive calls");
    Pointer(player,0x6C,nullptr);Pointer(player,0x298,actorModel);
    Put(sys,0x48,++currentFrame);InteractionGame::Tick(reinterpret_cast<std::uintptr_t>(player),Frame,Commit,nullptr);
    Require(!last.supported&&!last.wristWorld[0].valid,"AimTarget +298 falsely accepted as animation Model fallback");Run();
    Pointer(image+0x3A0000,0x9C,image+0xE69A0);Run();
    Require(last.candidateCount==2,"non-native direct implementation entry accepted in item vtable");
    Pointer(image+0x3A0000,0x9C,image+0xEA7F0);Run();
    Require(last.candidateCount==3,"real SetRootTM forwarding thunk excluded world weapon");
    const auto oldCallbacks=callbacks;InteractionGame::Tick(reinterpret_cast<std::uintptr_t>(player),Frame,Commit,nullptr,&geometry);Require(callbacks==oldCallbacks,"repeat model/render frame not deduplicated");
    HANDLE worker=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);WaitForSingleObject(worker,INFINITE);CloseHandle(worker);
    const auto weaponCompletions=itemCompletions;
    Request(Kind::Pickup,0,1,1);Run();Require(accepted&&adds==1&&Get<std::uint32_t>(player,0x328)==1&&itemCompletions==weaponCompletions+1,"left pickup completes native owned weapon protocol");Run();Require(last.hand[0].ref==1,"left held snapshot");
    Request(Kind::Pickup,1,2,2);Run();Require(accepted&&Get<std::uint32_t>(player,0x3A8)==2&&itemCompletions==weaponCompletions+2,"independent right pickup completes native owned weapon protocol");Run();
    Request(Kind::Drop,1,2,3);cannotDrop=true;const auto beforeForbiddenDrop=drops;Run();Require(!accepted&&drops==beforeForbiddenDrop&&Get<std::uint32_t>(player,0x3A8)==2&&Get<std::uint32_t>(objects[1],0x58)==7,"non-droppable mission equipment lost hand/ownership");cannotDrop=false;
    Request(Kind::Stow,0,1,3);requested.storagePocket=1;Run();Require(accepted&&!Get<std::uint32_t>(player,0x328)&&Get<int>(objects[0],0x4C)==2,"left hand stow into right pocket ownership/state");Run();Require(last.stored[1].ref==1&&last.stored[1].inInventory,"stowed object exposed at requested pocket for draw");
    const auto originalWrist=geometry.wristWorld[1];
    geometry.wristWorld[1].position[1]=120;geometry.wristWorld[1].position[2]=60;Run();
    const auto beforeReleaseResets=bodyResets,beforeReleaseZero=zeroVelocities;
    Request(Kind::Drop,1,2,4);Sleep(12);geometry.wristWorld[1].position[0]+=3;
    dropDelay=65;Run();dropDelay=0;
    Require(accepted&&drops==1&&!Get<std::uint32_t>(objects[1],0x58)&&velocities==1,"native drop exceeding the tracking freshness window retains the measured launch velocity");
    Require(poses[1].position[1]==120&&poses[1].position[2]==60,"release above a tabletop uses the final solved wrist, not the actor shoulder or former pickup root");
    Require(bodyResets==beforeReleaseResets+1&&zeroVelocities==beforeReleaseZero+1&&physicalPoses[1].position[1]==120&&physicalPoses[1].position[2]==60,
        "the collision body starts above the table too, with native drop velocity cleared before measured throw motion");
    geometry.wristWorld[1]=originalWrist;poses[1]=originalWrist;Run();
    const auto oldAdds=adds;const auto oldNotifications=pickupNotifications;const auto oldCompletions=itemCompletions;
    Request(Kind::Pickup,1,1,5);Run();Require(accepted&&adds==oldAdds&&pickupNotifications==oldNotifications&&itemCompletions==oldCompletions&&Get<std::uint32_t>(player,0x3A8)==1,"draw same hidden item into opposite hand without clone/mission pickup duplicate");Run();
    Request(Kind::Drop,1,1,6);requested.expectedHeld[0]=123;const auto oldDrops=drops;Run();Require(!accepted&&drops==oldDrops,"stale expected other hand mutated item");
    Request(Kind::Drop,1,1,7);requested.generation--;Run();Require(!accepted&&drops==oldDrops,"stale scene generation mutated item");
    Request(Kind::Stow,1,1,8);failState=true;Run();Require(!accepted&&Get<std::uint32_t>(player,0x3A8)==1,"failed native state detached item");failState=false;
    Request(Kind::Drop,1,1,9);Run();Require(accepted,"right cleanup drop");Run();
    Request(Kind::Pickup,0,3,10);Run();Require(accepted,"left-primary two-handed attach rejected");Run();Require(last.hand[0].twoHanded&&!last.hand[1].ref,"left two-handed primary native ref");
    Request(Kind::Pickup,1,1,11);Run();Require(accepted,"free slot may acquire an ordinary item alongside a rifle");Run();
    Request(Kind::Drop,1,1,12);Run();Require(accepted&&Get<std::uint32_t>(player,0x328)==3,"dropping second item preserves rifle");Run();
    Request(Kind::Drop,0,3,13);Run();Require(accepted,"left two-handed physical drop");Run();
    Request(Kind::Pickup,1,3,14 );Run();Require(accepted,"two-handed right primary pickup");Run();Require(last.hand[1].twoHanded&&!last.hand[0].ref,"two-handed has one primary native ref");
    Request(Kind::Stow,1,3,15 );Run();Require(!accepted,"large rifle stowed without native pocket support");Request(Kind::Drop,1,3,16 );Run();Require(accepted,"two-handed physical drop");Run();
    Request(Kind::Pickup,0,1,17);failAttach=true;Run();Require(!accepted&&!Get<std::uint32_t>(objects[0],0x58)&&!Get<std::uint32_t>(player,0x328),"failed attach not rolled back to world");failAttach=false;
    const auto pdaScene=last.sceneGeneration,actionGeneration=last.generation;
    Put(engine,0xBC,std::uint8_t(1));Request(Kind::Pickup,0,1,18);const auto oldAttachments=attachments;Run();Require(!accepted&&attachments==oldAttachments&&!last.gameplay,"pause gate mutated game");Put(engine,0xBC,std::uint8_t(0));Run();
    Require(last.sceneGeneration==pdaScene&&last.generation!=actionGeneration,"PDA scene identity is stable across native pause while action epochs invalidate old commands");
    Pointer(nearBlock,4,nearBlock);Put(nearTable,0x14,4);Run();Require(last.candidateCount==0,"cyclic nearTable table accepted");Pointer(nearBlock,4,nullptr);Put(nearTable,0x14,3);
    geometry.wristWorld[0].position[0]=NAN;Request(Kind::Pickup,0,1,18 );Run();Require(!accepted&&!last.supported,"invalid postIK pose accepted");geometry.wristWorld[0]=Pose(10);
    Run();Request(Kind::Pickup,0,1,20);swapRoot=true;const auto beforeSceneAdds=adds;Run();Require(!accepted&&adds==beforeSceneAdds,"scene root changed during producer but command committed");Run();
    Require(last.sceneGeneration!=pdaScene,"PDA resets only when the actual native scene changes");
    Request(Kind::Pickup,0,1,21);failAdd=true;Run();Require(!accepted&&!Get<std::uint32_t>(objects[0],0x58)&&!Get<std::uint32_t>(player,0x328),"partially applied AddItem failure not restored to world");failAdd=false;Run();
    Request(Kind::Pickup,0,1,22);failState=true;Run();Require(!accepted&&!Get<std::uint32_t>(objects[0],0x58),"pickup SetState failure stranded inventory ownership");failState=false;Run();
    Put(pickupAction,0x48,std::uint32_t(1));Request(Kind::Pickup,0,1,23);const auto beforeHiddenAdds=adds;Run();Require(!accepted&&adds==beforeHiddenAdds&&last.candidateCount==0,"hidden/disabled engine pickup action overridden");Put(pickupAction,0x48,std::uint32_t(0));
    const auto disabledCallbacks=callbacks,disabledAcks=acks;
    const auto disabledMutations=adds+attachments+slips+drops+states;
    InteractionGame::SetEnabled(false);Request(Kind::Pickup,0,1,19 );Run();
    Require(!accepted&&!last.gameplay&&callbacks==disabledCallbacks+1&&acks==disabledAcks+1&&
        adds+attachments+slips+drops+states==disabledMutations,
        "disabled adapter must publish inert context and rejected ACK without native mutations");
    Require(acks>=16&&slips>=4&&states>=5,"native command/state coverage");
    Require(pickupNotifications==5,"one mission pickup callback per accepted world acquisition");
    Require(weaponStates>0,"real weapon SetState override not dispatched");
    InteractionGame::SetEnabled(true);Run();
    Id(0x340110,0x120);Put(objects[0],0x84,12);Put(templates[0],0x4C,0);
    SetSceneAmmoOfferForTests(OfferAmmo);const auto protectedAdds=adds;
    Request(Kind::Pickup,0,1,8000);Run();Require(!accepted&&adds==protectedAdds&&!Get<std::uint32_t>(objects[0],0x58),"failed physical ammo grab cannot fall through to consumable collection");
    ammoOfferResult=SceneAmmoBridge::Offered::Held;Request(Kind::Pickup,0,1,8001);Run();
    Require(accepted&&adds==protectedAdds&&!Get<std::uint32_t>(objects[0],0x58),"successful physical carry preserves original world object and reserve");
    SetSceneAmmoOfferForTests(nullptr);InteractionGame::SetEnabled(false);Run();InteractionGame::SetEnabled(true);Run();
    const auto beforeAmmoAttachments=attachments;
    Request(Kind::Pickup,0,1,1);Run();
    Require(accepted&&Get<int>(objects[0],0x84)==12&&Get<int>(objects[0],0x4C)==2&&
        attachments==beforeAmmoAttachments&&!Get<std::uint32_t>(player,0x328),"grip collects ammo in inventory without equipping or duplicating rounds");
    // Put that exact native ammo instance back in the scene, as a carried
    // magazine awaiting a chest release. Collection must be one-time and must
    // not attach the ammo to either native weapon hand.
    for(int i=0;i<invCount;++i)if(invRefs[i]==1){invRefs[i]=invRefs[--invCount];break;}SyncInventory();
    Put(objects[0],0x58,0u);Put(objects[0],0x4C,1u);Run();
    const auto carriedAdds=adds,carriedAttachments=attachments;
    Require(!CollectSceneAmmo(reinterpret_cast<std::uintptr_t>(otherPlayer),1),"scene ammo cannot be collected for a different player");
    Require(CollectSceneAmmo(reinterpret_cast<std::uintptr_t>(player),1)&&adds==carriedAdds+1&&attachments==carriedAttachments,"chest stow uses native inventory and preserves hand equipment");
    Require(!CollectSceneAmmo(reinterpret_cast<std::uintptr_t>(player),1)&&adds==carriedAdds+1,"same magazine cannot grant reserve twice");
    geometry.wristWorld[0]=Pose(150);geometry.pickupWorld[0]=Pose(15);
    InteractionGame::ConfigurePickup(.85f);poses[1].position[0]=97;Run();
    Request(Kind::Pickup,0,2,2);Run();
    Require(accepted&&Get<std::uint32_t>(player,0x328)==2,"fresh controller pickup remains reachable when anatomical wrist is clamped away from the floor");
    geometry.pickupWorld[1]=geometry.pickupWorld[0];Run();
    const auto transferAdds=adds,transferDrops=drops,transferNotifications=pickupNotifications;
    Request(Kind::Transfer,1,2,3);Run();
    Require(accepted&&!Get<std::uint32_t>(player,0x328)&&Get<std::uint32_t>(player,0x3A8)==2&&
        adds==transferAdds&&drops==transferDrops&&pickupNotifications==transferNotifications,
        "handoff transfers the exact inventory instance without a world drop, clone or pickup notification");
    Pointer(engine,0x90,baseGeom);Run();Put(templates[1],0x160,ItemPolicy::Bomb);Put(templates[1],0x4C,1000);Put(templates[1],0x50,1000);
    Id(0x340120,0x111);Put(image,0x5B1548,std::uint32_t(0x111));Put(image,0x5B154C,std::uint32_t(0xFFF));
    // The actual mine has a SetState override, unlike the old weapon-shaped
    // fixture. Rejecting it invalidated both hands before Drop was even emitted.
    Pointer(image+0x3A1000,0x25C,image+0x24AAD0);Jump(0x24AAD0,reinterpret_cast<void*>(&MineState));
    Put(objects[1],0x81,static_cast<unsigned char>(1));cannotDrop=true;Run();
    Require(last.supported&&last.hand[1].valid&&last.hand[1].type==ItemPolicy::Bomb,"inventory mine is not rejected by undocumented +81 byte");
    Request(Kind::Drop,1,2,4);Run();Require(accepted&&drops==transferDrops+1,"physical mine release uses native rigid-body drop despite the vanilla keyboard restriction");cannotDrop=false;
    Require(mineRegistrations==1&&Get<unsigned>(player,0x12B8)==1&&Get<std::uintptr_t>(player,0x12BC)==reinterpret_cast<std::uintptr_t>(objects[1]),"released mine enters the actual native detonator list");
    geometry.pickupWorld[1]=poses[1];Run();Request(Kind::Pickup,1,2,5);Run();
    Require(accepted,"released real-vtable mine can be reacquired using its SetState override");Run();
    Require(mineRemovals==1&&Get<unsigned>(player,0x12B8)==0,"reacquiring mine unregisters the exact instance before another placement");
    Request(Kind::PlaceMine,1,2,6);const auto beforeAirDrops=drops,beforeAirSlips=slips;Run();
    Require(!accepted&&drops==beforeAirDrops&&slips==beforeAirSlips&&Get<std::uint32_t>(player,0x3A8)==2,"air trigger cannot detach or arm the held mine");
    surfaceHit=true;
    for(const auto ref:{7u,1u}){surfaceRef=ref;Request(Kind::PlaceMine,1,2,6);Run();
        Require(!accepted&&drops==beforeAirDrops&&slips==beforeAirSlips,"player and item collision hits are not mounting surfaces");}
    surfaceRef=20;surfaceFraction=1.1f;Request(Kind::PlaceMine,1,2,6);Run();
    Require(!accepted&&slips==beforeAirSlips,"surface beyond the short ray cannot detach the mine");surfaceFraction=.5f;
    Put(player,0x12B8,4u);Request(Kind::PlaceMine,1,2,6);Run();
    Require(!accepted&&slips==beforeAirSlips,"invalid native detonator list rejected before detachment");Put(player,0x12B8,0u);
    surfaceHit=expectPlacement=diagonalSurface=ownMineOcclusion=true;Request(Kind::PlaceMine,1,2,6);Run();
    Require(accepted&&mineRegistrations==2&&Get<unsigned>(player,0x12B8)==1&&surfaceQueries>=12,
        "diagonal surface behind our held mine is reachable and registers the same mine");
    Require(poses[1].basis[5]==-1&&poses[1].position[2]>0,"mounting face follows wall normal and stays outside its surface");
    expectPlacement=surfaceHit=diagonalSurface=ownMineOcclusion=false;geometry.pickupWorld[1]=poses[1];Run();Request(Kind::Pickup,1,2,7);Run();
    Require(accepted&&mineRemovals==2,"a placed mine remains recoverable without a stale detonator entry");Run();
    Request(Kind::Drop,1,2,8);Run();Require(accepted,"mine drops repeatedly without hiding the other hand");
    geometry.pickupWorld[1]=poses[1];Run();Request(Kind::Pickup,1,2,9);Run();Require(accepted,"mine lifecycle pickup for duplicate check");Run();
    Pointer(player,0x12BC,objects[1]);Put(player,0x12B8,1u);const auto registeredBefore=mineRegistrations;
    Request(Kind::Drop,1,2,10);Run();Require(accepted&&mineRegistrations==registeredBefore&&Get<unsigned>(player,0x12B8)==1,"already registered mine never consumes a second detonator slot");
    geometry.pickupWorld[1]=poses[1];Run();Request(Kind::Pickup,1,2,11);Run();Require(accepted,"mine lifecycle pickup for failed registration");Run();
    registrationNoOp=true;Request(Kind::Drop,1,2,12);Run();
    Require(accepted&&InteractionGame::Snapshot().lastDropFailure==5&&!Get<unsigned>(player,0x12B8),
        "native registration must be observed, while a completed world drop keeps truthful ownership acknowledgement");registrationNoOp=false;
    geometry.pickupWorld[1]=poses[1];Run();Request(Kind::Pickup,1,2,13);Run();Require(accepted,"mine callback fixture pickup");Run();
    replaceControlOnBomb=reenterOnBomb=true;const auto beforeReplacedNotify=hitmanPlacedNotifications;
    Request(Kind::Drop,1,2,14);Run();Require(accepted&&hitmanPlacedNotifications==beforeReplacedNotify+1,
        "native placement reloads replacement mission control and blocks reentrant item mutation");
    replaceControlOnBomb=reenterOnBomb=false;Pointer(data,0xA48,levelControl);
    geometry.pickupWorld[1]=poses[1];Run();Request(Kind::Pickup,1,2,15);Run();Require(accepted,"mine scene-change fixture pickup");Run();
    Sleep(12);geometry.wristWorld[1].position[0]+=3;replaceSceneOnBomb=true;
    const auto beforeSceneNotify=hitmanPlacedNotifications,beforeSceneVelocity=velocities;
    Request(Kind::Drop,1,2,16);Run();Require(accepted&&hitmanPlacedNotifications==beforeSceneNotify&&velocities==beforeSceneVelocity,
        "mission scene transition suppresses stale completion callbacks and throw velocity");
    replaceSceneOnBomb=false;Pointer(engine,0x90,baseGeom);geometry.pickupWorld[1]=poses[1];Run();
    Request(Kind::Pickup,1,2,17);Run();Require(accepted,"mine removal fixture pickup");Run();
    consumeMineOnRegister=true;const auto beforeConsumedNotify=bombPlacedNotifications;
    Request(Kind::Drop,1,2,18);Run();Require(accepted&&InteractionGame::Snapshot().lastDropFailure==5&&bombPlacedNotifications==beforeConsumedNotify,
        "native removal of the released mine blocks callbacks with a dead object reference");
    consumeMineOnRegister=missingMine=false;Put(player,0x12B8,0u);
    // Start a new adapter epoch so the following historical transaction IDs
    // remain local to their original fixture section.
    InteractionGame::SetEnabled(false);Run();InteractionGame::SetEnabled(true);Run();
    Pointer(image+0x3A1000,0x25C,image+0x114C70);
    Object(barrelMarker,0x3B1000,0x3401C0,0x400);Pointer(templates[2],0x14C,barrelMarker);
    Jump(0xE5E40,reinterpret_cast<void*>(&Marker));Jump(0x10FAE0,reinterpret_cast<void*>(&Chamber));
    Pointer(image+0x3A2000,0x2EC,image+0x10FAE0);Put(objects[2],0x94,6);Put(templates[2],0x160,2);poses[2]=Pose(10);
    geometry.pickupWorld[0]=Pose(10);geometry.pickupWorld[0].position[2]=120;Run();
    Request(Kind::Pickup,0,3,7);Run();
    Require(accepted&&Get<std::uint32_t>(player,0x328)==3&&Get<unsigned char>(objects[2],0x98)==1&&Get<int>(objects[2],0x94)==6,
        "loaded left-first firearm can be grabbed at its barrel and initializes the native chamber without creating a round");
    for(int mode:{7,8}) {
        cameraControl.Mode(mode);Run();const auto before=drops;
        Request(Kind::Drop,0,3,100+mode);Run();
        Require(!last.gameplay&&!accepted&&drops==before&&Get<std::uint32_t>(player,0x328)==3,
            "scripted camera without cutscene flag rejects physical item mutations");
        cameraControl.Mode(2);Run();Require(last.gameplay,"player camera resumes interaction after dialogue");
    }
    // Emulate the actual bug: attached item root never followed the player.
    Put(templates[0],0x160,0);Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    Put(objects[0],0x4C,1);Id(0x340110,0x110);
    Add(inventory,nullptr,1);Attach(1,player,1);Run();
    const auto oldFloor=poses[0];staleAttachedRoot=true;
    geometry.wristWorld[1].position[0]+=250;
    geometry.actionBusy=true;Request(Kind::Drop,1,1,300);Run();
    Require(!accepted&&Get<std::uint32_t>(player,0x3A8)==1,"native reload pose excludes premature drop even without a linked action");
    geometry.actionBusy=false;
    Request(Kind::Drop,1,1,300);requested.releaseOffset[2]=10000;Run();
    Require(!accepted&&Get<std::uint32_t>(player,0x3A8)==1,"invalid retained grip offset cannot detach a native item");
    Request(Kind::Drop,1,1,300);requested.releaseOffset[2]=-30;Run();
    Require(accepted&&poses[0].position[0]==geometry.wristWorld[1].position[0]&&poses[0].position[0]!=oldFloor.position[0]&&
        poses[0].position[2]==geometry.wristWorld[1].position[2]-30,"drop uses current wrist and retained foregrip offset, not stale pickup root");
    staleAttachedRoot=false;
    // Coin is a general item; it must bypass vanilla CanDrop just like a mine.
    Put(templates[1],0x160,0x12C);Put(templates[1],0x4C,0);Id(0x340120,0x100);cannotDrop=true;
    Add(inventory,nullptr,2);Attach(0,player,2);Run();
    Require(last.supported&&last.hand[0].type==0x12C&&last.hand[0].hands==1,"real coin enum value normalizes a hands=0 inventory template");
    Request(Kind::Drop,0,2,301);Run();
    Require(accepted&&!Get<std::uint32_t>(player,0x328)&&!Get<std::uint32_t>(objects[1],0x58),"coin release drops the owned general-item instance");cannotDrop=false;
    Add(inventory,nullptr,1);Attach(1,player,1);Run();
    const auto beforeDeferred=velocities;bodyReady=false;
    Sleep(12);geometry.pickupWorld[1].position[0]+=4;geometry.wristWorld[1].position[0]+=4;
    const float rolledBasis[]{0,0,1,.5f,.8660254f,0,.8660254f,-.5f,0};
    geometry.heldRef[1]=1;geometry.heldWorld[1]=geometry.wristWorld[1];
    std::memcpy(geometry.heldWorld[1].basis,rolledBasis,sizeof(rolledBasis));
    Request(Kind::Drop,1,1,302);Run();Require(accepted&&velocities==beforeDeferred,"drop succeeds before deferred rigid body registration");
    geometry.heldRef[1]=0;geometry.heldWorld[1]={};
    bodyReady=flattenDeferredRoot=true;Sleep(6);Run();flattenDeferredRoot=false;
    Require(velocities==beforeDeferred+1&&std::memcmp(lastImpulseBasis,rolledBasis,sizeof(rolledBasis))==0,
        "deferred rigid body receives the released item orientation even if native initialization flattened its root");
    Run();Require(velocities==beforeDeferred+1,"pending throw cannot replay an impulse");
    Pointer(physics,0,image+0x381D24);Pointer(physics,0x24,objects[0]);Put(physics,0xE8,2u);
    Pointer(physics,0x38,particles);Put(physics,0x44,5);
    Put(image,0x3FE568,1500);Put(image,0x381C10,1.333333f);Put(image,0x381B10,10000.f);
    Jump(0x16DBB0,reinterpret_cast<void*>(&GetParticle));Jump(0x16DB80,reinterpret_cast<void*>(&SetParticle));
    for(int i=1;i<=4;++i){Put(particles,i*0x34+0xC,float(i));Put(particles,i*0x34+0x10,100.f);Put(particles,i*0x34+0x18,42.f);Put(particles,i*0x34+0x30,1.f);}
    const auto cps=reinterpret_cast<std::uintptr_t>(physics+0x34);
    InteractionGame::ConfigureThrowGravity(.55f);
    InteractionGame::ApplyThrowGravityForTests(cps+4,.01f);
    Require(Get<float>(particles,0x34+0x10)==100,"gravity changed an unrelated particle system");
    InteractionGame::ApplyThrowGravityForTests(cps,.01f);
    for(int i=1;i<=4;++i)Require(std::fabs(Get<float>(particles,i*0x34+0x10)-100.09f)<.0001f&&
        Get<float>(particles,i*0x34+0xC)==i&&Get<float>(particles,i*0x34+0x18)==42,"gravity correction preserves lateral motion and native previous positions");
    auto corrected=Get<float>(particles,0x34+0x10);
    InteractionGame::ApplyThrowGravityForTests(cps,.2f);
    Require(Get<float>(particles,0x34+0x10)==corrected,"a paused/stalled frame accumulated a large gravity impulse");
    // Native dropped guns may still have an inventory REF-table entry.
    Add(inventory,nullptr,1);Put(objects[0],0x58,0u);Put(objects[0],0x4C,1u);
    Put(physics,0xE8,0u);InteractionGame::ObserveThrownHitsForTests();Put(physics,0xE8,2u);
    InteractionGame::ObserveThrownHitsForTests();InteractionGame::ApplyThrowGravityForTests(cps,.01f);
    Require(Get<float>(particles,0x34+0x10)>corrected+.08f,"hit observer revoked a dropped gun's gravity receipt during native suspension/inventory retention");
    corrected=Get<float>(particles,0x34+0x10);invCount=0;SyncInventory();
    const auto who=reinterpret_cast<std::uintptr_t>(player),thrown=reinterpret_cast<std::uintptr_t>(objects[0]);
    Require(!InteractionGame::RegisterThrownGeometry(who,2,thrown)&&
        !InteractionGame::RegisterThrownGeometry(reinterpret_cast<std::uintptr_t>(otherPlayer),1,thrown),
        "detached flight rejects a mismatched REF or another player");
    Require(InteractionGame::RegisterThrownGeometry(who,1,thrown),"detached geometry enrolls its exact active native body");
    // A cloned magazine is a ZGeom, not ZItem. Its +4C/+58 bytes must never be
    // interpreted as item state/owner; native body/REF/scene own the receipt.
    Put(objects[0],0x4C,0xccccccccu);Put(objects[0],0x58,0xccccccccu);
    InteractionGame::ApplyThrowGravityForTests(cps,.01f);
    Require(std::fabs(Get<float>(particles,0x34+0x10)-corrected-.09f)<.0001f,
        "detached magazine receives weapon gravity without relying on ZItem layout");
    Put(objects[0],0x4C,1u);Put(objects[0],0x58,0u);
    Put(physics,0xE8,0u);const auto beforeSuspended=Get<float>(particles,0x34+0x10);
    Require(!InteractionGame::RegisterThrownGeometry(who,1,thrown),"held/suspended native magazine cannot enroll");
    InteractionGame::ApplyThrowGravityForTests(cps,.01f);
    Require(Get<float>(particles,0x34+0x10)==beforeSuspended,"catching a detached magazine stops its gravity lease");
    Put(physics,0xE8,2u);Pointer(physics,0x24,objects[1]);
    Require(!InteractionGame::RegisterThrownGeometry(who,1,thrown),"foreign native body owner is rejected");Pointer(physics,0x24,objects[0]);
    Put(physics,0x44,4);Require(!InteractionGame::RegisterThrownGeometry(who,1,thrown),"unsupported particle layout is rejected");Put(physics,0x44,5);
    Require(InteractionGame::RegisterThrownGeometry(who,1,thrown),"supported detached flight can restart");
    Pointer(engine,0x90,physics);InteractionGame::ApplyThrowGravityForTests(cps,.01f);
    Require(Get<float>(particles,0x34+0x10)==beforeSuspended,"scene replacement expires detached gravity assistance");Pointer(engine,0x90,baseGeom);
    for(int i=1;i<=4;++i)Put(particles,i*0x34+0x10,corrected);
    Require(InteractionGame::RegisterThrownGeometry(who,1,thrown),"fresh detached receipt before inventory pickup");
    Put(pickupAction,0x48,std::uint32_t(1));geometry.pickupWorld[1]=geometry.wristWorld[1];
    Put(physics,0xE0,static_cast<unsigned short>(3));
    failAttach=true;Request(Kind::Pickup,1,1,303);Run();failAttach=false;
    Require(!accepted&&Get<unsigned short>(physics,0xE0)==3,
        "failed air catch restores queued native collision sounds for the world item");
    Request(Kind::Pickup,1,1,303);Run();
    Require(accepted&&Get<std::uint32_t>(player,0x3A8)==1,
        "exact recently thrown rigid body can be caught while native pickup UI is unavailable");
    Require(Get<unsigned short>(physics,0xE0)==0,"successful air catch clears pending rigid-body impact sounds before reattachment");
    InteractionGame::ApplyThrowGravityForTests(cps,.01f);
    Require(Get<float>(particles,0x34+0x10)==corrected,"caught item retained per-flight gravity assistance");
    // A native type3 aggregate is an inventory representation, not a firing
    // pistol. Acquiring it physically creates one selected-hand pistol and a
    // separately available peer while preserving an unrelated opposite item.
    Slip(1,player);Slip(0,player);invCount=0;SyncInventory();
    for(int i=0;i<3;++i){Put(objects[i],0x58,std::uint32_t(0));Put(objects[i],0x4C,1);}
    Put(pickupAction,0x48,std::uint32_t(0));
    Put(templates[0],0x160,3);Put(templates[0],0x4C,1);Put(objects[0],0x94,11);poses[0]=Pose(10);
    Object(templates[3],0x399F54,0x340230,0x200);Put(templates[3],0x160,2);Put(templates[3],0x4C,1);Put(templates[3],0x50,0);
    Put(templates[1],0x160,0xA);Put(templates[1],0x4C,1);Put(templates[1],0x50,0);Put(objects[1],0x94,7);
    geometry.wristWorld[0]=geometry.pickupWorld[0]=Pose(10);geometry.wristWorld[1]=geometry.pickupWorld[1]=Pose(15);
    Add(inventory,nullptr,2);Attach(1,player,2);Run();
    failFactoryCall=factoryCalls+2;const auto oldDestroyed=destroyCalls;
    Request(Kind::Pickup,0,1,1000);Run();
    Require(!accepted&&destroyCalls==oldDestroyed+1&&!freshAlive[0]&&!freshAlive[1]&&
        Get<int>(objects[0],0x94)==11&&Get<int>(objects[0],0x4C)==1&&Get<std::uint32_t>(player,0x3A8)==2,
        "second factory failure destroys only fresh clone and preserves aggregate rounds/opposite hand");
    failFactoryCall=0;failAttach=true;Request(Kind::Pickup,0,1,1001);Run();failAttach=false;
    Require(!accepted&&!freshAlive[0]&&!freshAlive[1]&&invCount==1&&invRefs[0]==2&&
        Get<int>(objects[0],0x94)==11&&!Get<std::uint32_t>(player,0x328),
        "failed clone attach restores ownership without duplicate ammunition");
    failAdd=true;Request(Kind::Pickup,0,1,1002);Run();failAdd=false;
    Require(!accepted&&!freshAlive[0]&&!freshAlive[1]&&invCount==1&&Get<int>(objects[0],0x94)==11,
        "partially successful native Add rolls back new clone inventory entries");
    failPeerVerification=true;Request(Kind::Pickup,0,1,1003);Run();failPeerVerification=false;
    Require(!accepted&&!freshAlive[0]&&!freshAlive[1]&&invCount==1&&Get<int>(objects[0],0x94)==11,
        "peer inventory state failure rolls back both clones before consuming source");
    failPeerVerification=true;failSlip=true;const auto beforeFailedSlipDestroy=destroyCalls;
    Request(Kind::Pickup,0,1,1004);Run();failPeerVerification=false;failSlip=false;
    Require(!accepted&&Snapshot().lastPairSplitFailure==6&&freshAlive[0]&&!freshAlive[1]&&
        destroyCalls==beforeFailedSlipDestroy+1&&Get<std::uint32_t>(player,0x328)==4&&Get<std::uint32_t>(objects[3],0x58)==7&&
        Get<int>(objects[3],0x94)==0&&!Get<unsigned char>(objects[3],0x98)&&Get<int>(objects[0],0x94)==11&&invCount==2,
        "failed cleanup detach never destroys a still-held instance or duplicates aggregate ammunition");
    Slip(0,player);poses[3]=Pose(10);Drop(player,nullptr,objects[3],true,false);Destroy(objects[3],nullptr);Run();
    foreignAfterAdd=true;const auto beforeForeignDestroy=destroyCalls;
    Request(Kind::Pickup,0,1,1004);Run();foreignAfterAdd=false;
    Require(!accepted&&Snapshot().lastPairSplitFailure==6&&freshAlive[0]&&!freshAlive[1]&&
        Get<std::uint32_t>(objects[3],0x58)==99&&Get<int>(objects[3],0x94)==6&&Get<unsigned char>(objects[3],0x98)&&
        destroyCalls==beforeForeignDestroy+1&&!Get<std::uint32_t>(player,0x328),
        "foreign-owner callback prevents rollback from clearing, unowning or destroying another actor's item");
    RemoveInventory(4);Put(objects[3],0x58,std::uint32_t(0));Destroy(objects[3],nullptr);Run();
    const auto splitNotifications=pickupNotifications;Request(Kind::Pickup,0,1,1004);Run();
    Require(accepted&&haveAcknowledgedHands&&acknowledgedHands[0].ref==4&&acknowledgedHands[0].type==2&&
        acknowledgedHands[0].inInventory&&acknowledgedHands[1].ref==2&&Get<std::uint32_t>(player,0x328)==4&&
        Get<std::uint32_t>(player,0x3A8)==2&&Get<int>(objects[1],0x94)==7&&Get<int>(objects[3],0x94)==6&&
        Get<int>(objects[4],0x94)==5&&Get<int>(objects[4],0x4C)==2&&Get<std::uint32_t>(objects[4],0x58)==7&&
        Get<int>(objects[0],0x94)==0&&Get<int>(objects[0],0x4C)==2&&pickupNotifications==splitNotifications+1,
        "one selected-hand independent Silverballer, hidden inventory peer, exact total ammo and preserved other item");
    Item outside[2]{};Require(!ReadCommittedHands(1004,outside),"result must only be readable synchronously inside commit callback");
    const auto splitFactories=factoryCalls;Run();Request(Kind::Drop,0,4,1005);requested.throwMotion=false;Run();
    Require(accepted&&Get<int>(objects[3],0x94)==6&&!Get<std::uint32_t>(objects[3],0x58),"new pistol drops independently with its original ammunition");
    SetState(objects[4],nullptr,1,nullptr);Attach(0,player,5);Run();
    Require(Get<std::uint32_t>(player,0x328)==5&&Get<std::uint32_t>(player,0x3A8)==2&&
        Get<int>(objects[4],0x94)==5&&factoryCalls==splitFactories,"other inventory Silverballer may be drawn alone without reconstructing a native pair");
    const auto splitStats=Snapshot();Require(splitStats.pairSplitAttempts==7&&splitStats.pairSplitAccepted==1&&splitStats.pairSplitFailed==6,
        "split diagnostic attempts distinguish rejected native stages from completed conversions");
    // Pre-equipped inventory upgrades split before they are drawn. Neither
    // independent pistol is attached until the native inventory selects it.
    Slip(0,player);poses[4]=Pose(10);Drop(player,nullptr,objects[4],true,false);
    Destroy(objects[3],nullptr);Destroy(objects[4],nullptr);
    SetState(objects[0],nullptr,2,nullptr);Put(objects[0],0x94,9);Add(inventory,nullptr,1);
    const auto readyGeometry=geometry;geometry.bodyWorld={};geometry.headWorld={};
    geometry.wristWorld[0]=geometry.wristWorld[1]={};
    Sleep(510);Run();
    Require(!last.supported,"loadout conversion does not claim VR tracking is ready");
    geometry=readyGeometry;
    Require(!freshAlive[0]&&!freshAlive[1]&&Get<int>(objects[0],0x94)==9&&
        Get<std::uint32_t>(player,0x3A8)==2,"loadout preparation never disturbs an already held unrelated item");
    // World pickup still creates the exact independent instances used below.
    Drop(player,nullptr,objects[0],true,false);poses[0]=Pose(10);
    Request(Kind::Pickup,0,1,1006);Run();Require(accepted,"world pair pickup after deferred loadout preparation");
    SetState(objects[3],nullptr,2,nullptr);Slip(0,player);Run();
    // Reproduce an inventory redraw that exposes pooled reserve as the right
    // magazine. Preserve total ammunition while enforcing upgraded capacity.
    Pointer(image+0x3985CC,0x2F8,image+0x10FA20);
    SetState(objects[4],nullptr,1,nullptr);Slip(1,player);Attach(1,player,5);
    Put(objects[4],0x94,37);Put(objects[4],0x98,static_cast<unsigned char>(1));pistolReserve=20;
    Run();Require(Get<int>(objects[4],0x94)==8&&pistolReserve==49,"inventory-drawn Silverballer excess moves to reserve without losing or creating rounds");
    Run();Require(Get<int>(objects[4],0x94)==8&&pistolReserve==49,"magazine normalization cannot credit the same excess twice");
    pistolCapacity=12;Put(objects[4],0x94,30);Run();Require(Get<int>(objects[4],0x94)==13&&pistolReserve==66,"upgraded capacity is queried live");
    // Real weapon FireEnd leaves A0 set. A completed native reload can expose
    // a pooled count of 70; that idle latch must not suppress normalization.
    Put(objects[4],0xA0,static_cast<unsigned char>(1));Put(objects[4],0xA1,static_cast<unsigned char>(1));
    Put(objects[4],0x94,70);Run();Require(Get<int>(objects[4],0x94)==70&&pistolReserve==66,"active reload retains its temporary native ammo ownership");
    Put(objects[4],0xA1,static_cast<unsigned char>(0));Run();
    Require(Get<int>(objects[4],0x94)==13&&pistolReserve==123,"completed reload with latched FireEnd caps 70 rounds to upgraded capacity and returns excess to reserve");
    Run();Require(Get<int>(objects[4],0x94)==13&&pistolReserve==123,"reload overflow is refunded only once");
    Put(objects[4],0xA0,static_cast<unsigned char>(0));pistolReserve=66;
    refuseReserve=true;Put(objects[4],0x94,31);Run();Require(Get<int>(objects[4],0x94)==31&&pistolReserve==66,"refused reserve setter cannot erase overflow");
    refuseReserve=false;Put(objects[4],0x94,-1);Run();Require(Get<int>(objects[4],0x94)==0&&!Get<unsigned char>(objects[4],0x98)&&pistolReserve==66,"old negative magazine repairs to empty without creating reserve");
    Pointer(image+0x3985CC,0x2F8,nullptr);Put(objects[4],0x94,4);Slip(1,player);SetState(objects[4],nullptr,2,nullptr);
    SetState(objects[1],nullptr,1,nullptr);Attach(1,player,2);
    {
        unsigned char ladder[4]{};
        Pointer(player,0x5D0+17*4,ladder);
        Slip(1,player);SetState(objects[1],nullptr,2,nullptr);
        SetState(objects[3],nullptr,1,nullptr);Attach(0,player,4);
        geometry.retainLeftInventoryItem=true;
        Run();
        const auto priorDrops=drops, priorAdds=adds;
        const auto owner=Get<std::uint32_t>(objects[3],0x58);
        Slip(0,player);Attach(1,player,4);
        Pointer(player,0x654,ladder);
        Run();
        Require(Get<std::uint32_t>(player,0x328)==4&&!Get<std::uint32_t>(player,0x3A8)&&
            owner&&Get<std::uint32_t>(objects[3],0x58)==owner&&drops==priorDrops&&adds==priorAdds,
            "a ladder mount's hand switch restores the exact held offhand without world pickup or release");
        Pointer(player,0x654,nullptr);Run();
        Slip(0,player);Attach(1,player,4);
        Pointer(player,0x654,ladder);
        geometry.retainLeftInventoryItem=false;Run();
        Require(!Get<std::uint32_t>(player,0x328)&&Get<std::uint32_t>(player,0x3A8)==4,
            "released left Grip leaves the native hand switch eligible for ordinary release");
        Pointer(player,0x654,nullptr);Pointer(player,0x5D0+17*4,nullptr);
        Slip(1,player);SetState(objects[3],nullptr,2,nullptr);
        SetState(objects[1],nullptr,1,nullptr);Attach(1,player,2);
    }
    // Exact offhand survives a native inventory draw. Snapshots use previous
    // idle observation when the menu itself already hid the left attachment.
    geometry.retainLeftInventoryItem=true;
    SetState(objects[3],nullptr,1,nullptr);Attach(0,player,4);Run();
    geometry.inventorySelecting=true;Slip(0,player);SetState(objects[3],nullptr,2,nullptr);Put(engine,0xBC,std::uint8_t(1));Run();
    Require(!Get<std::uint32_t>(player,0x328),"inventory retention waits until selection ends");
    geometry.inventorySelecting=false;Put(engine,0xBC,std::uint8_t(0));Slip(1,player);SetState(objects[1],nullptr,2,nullptr);
    SetState(objects[4],nullptr,1,nullptr);Attach(1,player,5);geometry.actionBusy=true;Run();
    Require(!Get<std::uint32_t>(player,0x328),"inventory retention waits for native draw animation to complete");
    geometry.actionBusy=false;Run();
    Require(Get<std::uint32_t>(player,0x328)==4&&Get<std::uint32_t>(player,0x3A8)==5&&
        Get<int>(objects[3],0x94)==5&&Get<int>(objects[4],0x94)==4,
        "new right inventory weapon preserves exact left pistol and both magazine counts");
    geometry.inventorySelecting=true;Run();Slip(0,player);SetState(objects[3],nullptr,2,nullptr);
    geometry.inventorySelecting=false;geometry.retainLeftInventoryItem=false;Run();
    Require(!Get<std::uint32_t>(player,0x328),"released grip cancels deferred offhand restoration");
    geometry.retainLeftInventoryItem=true;SetState(objects[3],nullptr,1,nullptr);Attach(0,player,4);Run();
    geometry.inventorySelecting=true;Run();Slip(0,player);SetState(objects[3],nullptr,2,nullptr);
    SetState(objects[1],nullptr,1,nullptr);Attach(0,player,2);geometry.inventorySelecting=false;Run();
    Require(Get<std::uint32_t>(player,0x328)==2,"new left-hand attachment is never replaced by retained inventory pistol");
    // Two independent long guns: vanilla offhand cleanup cannot revoke a
    // physical held grip. Reload/release explicitly withdraw that permission.
    Slip(0,player);SetState(objects[3],nullptr,1,nullptr);Attach(0,player,4);
    const auto leftTemplate=Resolve(Get<std::uint32_t>(objects[3],0x50));
    const int originalHands=Get<int>(leftTemplate,0x4C);Put(leftTemplate,0x4C,2);
    const auto rightObject=Resolve(Get<std::uint32_t>(player,0x3A8));
    const auto rightTemplate=Resolve(Get<std::uint32_t>(rightObject,0x50));
    const int rightHands=Get<int>(rightTemplate,0x4C);Put(rightTemplate,0x4C,2);
    geometry.retainIndependentLeftWeapon=true;Run();
#if defined(INTERACTION_DROP_GUARD_TEST)
    DiscardStub(0x1EC1E0,0,reinterpret_cast<void*>(&NativeDiscardLeft));
    DiscardStub(0x201270,1,reinterpret_cast<void*>(&NativeDiscardRight));
    Prefix(0x11E7A0,"b870c90000");Jump(0x11E7A5,reinterpret_cast<void*>(&Drop));
    Prefix(0x11C130,"81c1c802000081e9c8020000");Jump(0x11C13C,reinterpret_cast<void*>(&NativeRawLeft));
    Pointer(image+0x390E8C,0x4C0,image+0x11C130);
    Prefix(0x23114A,"8b4c24048b01ff90c0040000c3");
    Require(MH_Initialize()==MH_OK&&InstallNativeDiscardHooksForTests(),"both real native discard hooks install");
    Require(Snapshot().nativeDropHookReady[0]&&Snapshot().nativeDropHookReady[1],"symmetric discard hook readiness");
    Run(); // Hook installation time is not a tracked gameplay frame.
#endif
    const auto beforeGuardDrops=drops,beforeGuardAdds=adds,beforeGuardAttach=attachments;
    for(int i=0;i<80;++i){
        Require(SuppressNativeLeftDropForTests(reinterpret_cast<std::uintptr_t>(player)),"fresh independently held guns suppress native left-drop before audio/physics");
        Require(SuppressNativeLeftActionForTests(reinterpret_cast<std::uintptr_t>(player),5,4),"right-hand fire cannot queue animated discard of the independently gripped left weapon");
        Require(!SuppressNativeLeftActionForTests(reinterpret_cast<std::uintptr_t>(player),6,4)&&
            !SuppressNativeLeftActionForTests(reinterpret_cast<std::uintptr_t>(player),5,Get<std::uint32_t>(player,0x3A8)),
            "other native action IDs and the other weapon are not suppressed");
        Run();
    }
    Require(drops==beforeGuardDrops&&adds==beforeGuardAdds&&attachments==beforeGuardAttach,
        "independent retention never loops through native drop, add or attach notifications");
    const auto actor=reinterpret_cast<std::uintptr_t>(player);
    const auto rightRef=Get<std::uint32_t>(player,0x3A8);
#if defined(INTERACTION_DROP_GUARD_TEST)
    const auto rawLeft=reinterpret_cast<void*(__thiscall*)(void*)>(image+0x11C130);
    for(int i=0;i<80;++i){
        Require(!FireLeftSelection(player),"actual native fire call site cannot select the independent left gun for detach/drop");
        Require(rawLeft(player)==objects[3],"other raw item callers still see the exact left gun");
    }
    using Perform=void(__thiscall*)(void*,void*,bool,bool);
    const auto perform=reinterpret_cast<Perform>(image+0x11E7A0);
    const auto beforeDirect=drops;
    for(int i=0;i<80;++i){perform(player,objects[3],true,false);perform(player,rightObject,true,false);}
    Require(Snapshot().performDropHookReady&&Snapshot().performDropCalls==160&&
        Snapshot().blockedPerformDrops[0]==80&&Snapshot().blockedPerformDrops[1]==80&&drops==beforeDirect,
        "low-level direct physics drops are blocked for both exact independent guns");
    // A foreign item must reach the original even during independent retention.
    perform(player,objects[2],true,false);
    Require(drops==beforeDirect+1,"unrelated item is never protected by the held-gun guard");
#endif
    for(int id:{5,9}){
        Require(SuppressNativeLeftActionForTests(actor,id,4),"both left pocket and long-gun discard requests are blocked");
        Require(SuppressNativeLeftActionForTests(actor,id,0),"implicit current-left slot discard is protected after exact reference revalidation");
        Require(!SuppressNativeLeftActionForTests(actor,id,rightRef),"left discard cannot suppress a right-hand target");
    }
    for(int id:{6,10}){
        Require(SuppressNativeLeftActionForTests(actor,id,rightRef),"both right pocket and long-gun discard requests are blocked during dual fire");
        Require(SuppressNativeLeftActionForTests(actor,id,0),"implicit current-right slot discard is protected after exact reference revalidation");
        Require(!SuppressNativeLeftActionForTests(actor,id,4),"right discard cannot suppress a left-hand target");
    }
    unsigned char discardManager[8]{},discardAction[8]{};
    Pointer(player,0x17C,discardManager);Pointer(discardManager,4,discardAction);
    geometry.actionBusy=true;
    for(int id:{0,3,4,5,6,9,10}){
        Put(discardAction,4,id);Run();
        Require(SuppressNativeLeftActionForTests(actor,9,4)&&SuppressNativeLeftActionForTests(actor,10,rightRef),
            "native selection and pending discard do not revoke independent physical ownership");
#if defined(INTERACTION_DROP_GUARD_TEST)
        // Exercise fresh native updates, as during real alternating fire.
        // Hundreds of traced calls in one fixture frame can legitimately age
        // out the 100 ms lease on a busy Windows runner.
        for(unsigned shot=0;shot<80;++shot){Run();NativeDiscard(0,player,false);Run();NativeDiscard(1,player,false);}
        Require(!nativeDiscardCalls[0]&&!nativeDiscardCalls[1],"alternating native discards are blocked before physics/audio/slot side effects");
        Require(!nativeDiscardAudio[0]&&!nativeDiscardAudio[1],"blocked native discards never dispatch falling audio");
        Require(Get<std::uint32_t>(player,0x328)==4&&Get<std::uint32_t>(player,0x3A8)==rightRef,
            "native dual-fire discard callbacks preserve both exact slots without drop/re-attach");
#endif
    }
    Put(discardAction,4,8);Run();
    Require(!SuppressNativeLeftActionForTests(actor,9,4),"reload action is not mistaken for a cancellable discard");
#if defined(INTERACTION_DROP_GUARD_TEST)
    NativeDiscard(0,player,true);NativeDiscard(1,player,true);
    Require(nativeDiscardCalls[0]==1&&nativeDiscardCalls[1]==1&&nativeDiscardSilent,"reload forwards both original thiscall functions and arguments");
    Require(!Get<std::uint32_t>(player,0x328)&&!Get<std::uint32_t>(player,0x3A8),"unblocked native discard really clears both hand slots");
    Attach(0,player,4);Attach(1,player,rightRef);
#endif
    Pointer(player,0x17C,nullptr);geometry.actionBusy=false;Run();
    Put(objects[3],0x4C,8);Put(rightObject,0x4C,8);
    Put(objects[3],0xA3,static_cast<unsigned char>(1));Put(rightObject,0xA3,static_cast<unsigned char>(1));Run();
    Require(SuppressNativeLeftActionForTests(actor,9,0)&&SuppressNativeLeftActionForTests(actor,10,0),
        "simultaneous native firearm state does not release either independent long-gun slot");
    Put(objects[3],0x4C,1);Put(rightObject,0x4C,1);
    Put(objects[3],0xA3,static_cast<unsigned char>(0));Put(rightObject,0xA3,static_cast<unsigned char>(0));Run();
    Put(rightObject,0xA1,static_cast<unsigned char>(1));
    Require(!SuppressNativeLeftDropForTests(reinterpret_cast<std::uintptr_t>(player)),"native reload revokes left drop suppression immediately");
    Put(rightObject,0xA1,static_cast<unsigned char>(0));
    geometry.retainIndependentLeftWeapon=false;Run();
    Require(!SuppressNativeLeftDropForTests(reinterpret_cast<std::uintptr_t>(player)),"fresh grip release revokes native left drop suppression");
#if defined(INTERACTION_DROP_GUARD_TEST)
    NativeDiscard(0,player,false);NativeDiscard(1,player,false);
    NativeDiscard(0,otherPlayer,true);NativeDiscard(1,otherPlayer,true);
    Require(nativeDiscardCalls[0]==3&&nativeDiscardCalls[1]==3&&nativeDiscardSilent,"grip release and unrelated actors preserve native discard ABI");
    Require(nativeDiscardAudio[0]==1&&nativeDiscardAudio[1]==1,"real grip release retains normal falling audio");
    Attach(0,player,4);Attach(1,player,rightRef);
    const auto discardStats=Snapshot();
    Require(discardStats.blockedNativeDrops[0]==640&&discardStats.blockedNativeDrops[1]==560,
        "telemetry counts direct blocked drops separately from queued actions");
    Require(MH_DisableHook(MH_ALL_HOOKS)==MH_OK&&MH_Uninitialize()==MH_OK,"discard hooks detach cleanly");
#endif
    Slip(0,player);poses[3]=geometry.wristWorld[0];Drop(player,nullptr,objects[3],true,false);Run();
    Require(!Get<std::uint32_t>(player,0x328)&&Get<int>(objects[3],0x94)==5,
        "a completed world drop is never reversed by native add/attach recovery");
    geometry.retainIndependentLeftWeapon=false;geometry.retainLeftInventoryItem=false;
    Slip(0,player);SetState(objects[3],nullptr,2,nullptr);Run();
    Require(!Get<std::uint32_t>(player,0x328),"reload/released grip permits native offhand cleanup");
    Put(leftTemplate,0x4C,originalHands);
    Put(rightTemplate,0x4C,rightHands);
    // Essential tools use physical VR release and retain their exact world ref.
    Slip(0,player);Slip(1,player);SetState(objects[4],nullptr,2,nullptr);
    Put(templates[1],0x160,6);Put(templates[1],0x4C,2);Put(templates[1],0x50,1);
    Add(inventory,nullptr,2);SetState(objects[1],nullptr,1,nullptr);Attach(0,player,2);Run();
    Require(last.hand[0].twoHanded&&!last.hand[0].stowable,"large rifle cannot offer inventory storage");
    Request(Kind::Stow,0,2,1901);Run();Require(!accepted&&Get<std::uint32_t>(player,0x328)==2,"native adapter refuses a large rifle stow command");
    Id(0x340120,0x110);
    for(const int compact:{5,32,33}){
        Put(templates[1],0x160,compact);Run();
        Require(last.hand[0].twoHanded&&last.hand[0].stowable,"concealable SMGs allow storage despite the two-hands and size metadata");
    }
    Request(Kind::Stow,0,2,1898);Run();Require(accepted&&!Get<std::uint32_t>(player,0x328),"small two-hand SMG stows through its native size policy");
    Run();Request(Kind::Pickup,0,2,1899);Run();Require(accepted&&Get<std::uint32_t>(player,0x328)==2,"concealed SMG draws back without changing handedness");
    Id(0x340120,0x100);
    Put(templates[1],0x160,ItemPolicy::Bomb);Run();
    Request(Kind::Stow,0,2,1902);Run();Require(accepted&&!Get<std::uint32_t>(player,0x328)&&Get<int>(objects[1],0x4C)==2,"mine can be hidden in inventory without placement or detonation");
    std::uint64_t toolCommand=2000;
    for(int type:{ItemPolicy::Detonator,ItemPolicy::FiberWire,0x10A,0x119,0x11A,ItemPolicy::Painkillers}){
        Put(templates[1],0x160,type);Put(templates[1],0x4C,0);Put(templates[1],0x50,1000);
        Add(inventory,nullptr,2);SetState(objects[1],nullptr,1,nullptr);Attach(0,player,2);Run();
        Require(last.supported&&last.hand[0].valid&&last.hand[0].hands==1&&last.hand[0].stowable,
            "held right-action tool remains describable in the left transport hand");
        Request(Kind::Stow,0,2,toolCommand++);requested.storagePocket=0;Run();
        Require(accepted&&!Get<std::uint32_t>(player,0x328)&&Get<int>(objects[1],0x4C)==2,
            "small essential tool stows without dropping or losing its inventory instance");
        Run();Request(Kind::Pickup,0,2,toolCommand++);Run();
        Require(accepted&&Get<std::uint32_t>(player,0x328)==2,"stored essential tool draws back into the same hand");Run();
        Request(Kind::Transfer,1,2,toolCommand++);Run();
        Require(accepted&&Get<std::uint32_t>(player,0x3A8)==2&&!Get<std::uint32_t>(player,0x328),
            "native-action tool transfers back to the usable right hand");
        // Request deliberately uses the last observed pre-command snapshot.
        // Observe the completed handoff before issuing a release; stale hand
        // expectations must keep being rejected by the adapter's native guard.
        Run();Require(!last.hand[0].ref&&last.hand[1].ref==2,
            "tool release request observes the completed native handoff");
        const auto physicalDrops=drops;cannotDrop=true;Request(Kind::Drop,1,2,toolCommand++);Run();cannotDrop=false;
        Require(accepted&&drops==physicalDrops+1&&!Get<std::uint32_t>(player,0x3A8)&&
            !Get<std::uint32_t>(objects[1],0x58)&&Get<int>(objects[1],0x4C)==1,
            "VR tool release creates the exact world item despite the keyboard drop blacklist");
        Put(pickupAction,0x48,std::uint32_t(1));geometry.pickupWorld[0]=poses[1];Run();
        bool toolAvailable=false;for(std::size_t i=0;i<last.candidateCount;++i)
            toolAvailable|=last.candidates[i].ref==2&&last.candidates[i].pickable;
        Require(toolAvailable,"released essential tool remains physically grabbable without a keyboard pickup action");
        if(type==ItemPolicy::Painkillers){
            Request(Kind::Pickup,0,2,toolCommand++);Run();
            Require(accepted&&Get<unsigned>(player,0x328)==2&&Get<unsigned>(objects[1],0x58)==7,
                "released painkillers can be picked up by the other hand without duplicating the dose");
            Run();Request(Kind::Drop,0,2,toolCommand++);Run();Require(accepted,"reacquired medicine remains releasable");
        }
        Put(pickupAction,0x48,std::uint32_t(0));
    }
    Put(templates[1],0x160,0x10A);Add(inventory,nullptr,2);
    SetState(objects[1],nullptr,1,nullptr);Attach(0,player,2);
    Pointer(cameraControl.controller,0xB8,cameraControl.strategy);cameraControl.Mode(9);Run();
    const auto beforeBinocDrops=drops;Request(Kind::Drop,0,2,3000);Run();
    Require(!accepted&&drops==beforeBinocDrops&&Get<std::uint32_t>(player,0x328)==2,
        "binocular release waits for native camera cleanup before detaching its event");
    cameraControl.Mode(2);Run();Request(Kind::Drop,0,2,3001);Run();
    Require(accepted&&!Get<std::uint32_t>(player,0x328),"binocular release succeeds after camera restore");
    Put(templates[1],0x160,ItemPolicy::Detonator);Add(inventory,nullptr,2);
    SetState(objects[1],nullptr,1,nullptr);Attach(0,player,2);Run();
    Id(0x340110,0x111);Pointer(player,0x12BC,objects[0]);Put(player,0x12B8,1u);
    Request(Kind::UseDetonator,0,2,4000);Run();
    Require(accepted&&detonatorUses==1&&Get<std::uint32_t>(player,0x328)==2&&
        Get<std::uint32_t>(objects[1],0x58)==7&&Get<unsigned>(player,0x12B8)==0,
        "left detonator invokes native mines without detaching or swapping its item");
    Run();Request(Kind::UseDetonator,0,2,4001);Run();
    Require(!accepted&&detonatorUses==1,"empty mine list does not invoke the native detonation callback");
    // NPC keys/documents use native ITEMHANDS=0. A physical grip collects
    // the original instance and emits the mission callback without equipping it.
    Id(0x340130,0x100);Put(templates[2],0x4C,0);Put(templates[2],0x50,0);Put(templates[2],0x160,0);
    RemoveInventory(3);Put(objects[2],0x58,0u);Put(objects[2],0x4C,1);poses[2]=Pose(15);
    geometry.pickupWorld[1]=Pose(15);Run();
    bool collectible=false;for(std::size_t i=0;i<last.candidateCount;++i)
        collectible|=last.candidates[i].ref==3&&last.candidates[i].inventoryOnly&&last.candidates[i].pickable;
    Require(collectible,"zero-hand key/document remains a physical pickup candidate");
    const auto keyAttachments=attachments,keyNotifications=pickupNotifications;
    const auto keyLeft=Get<std::uint32_t>(player,0x328),keyRight=Get<std::uint32_t>(player,0x3A8);
    Request(Kind::Pickup,1,3,5000);Run();
    Require(accepted&&Get<std::uint32_t>(objects[2],0x58)==7&&Get<int>(objects[2],0x4C)==2&&
        Get<std::uint32_t>(player,0x328)==keyLeft&&Get<std::uint32_t>(player,0x3A8)==keyRight&&
        attachments==keyAttachments&&pickupNotifications==keyNotifications+1,
        "key collection preserves both hands and emits exactly one native mission pickup event");
    // Explicit inventory selection runs after resume and uses exact references.
    Slip(0,player);Slip(1,player);
    Add(inventory,nullptr,1);SetState(objects[0],nullptr,2,nullptr);
    Add(inventory,nullptr,2);SetState(objects[1],nullptr,1,nullptr);Attach(0,player,2);Run();
    Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),1,1),"queue hidden item for right grip");Run();
    Require(last.hand[1].ref==1&&last.hand[0].ref==2,"right inventory selection preserves left item");
    CancelInventory(reinterpret_cast<std::uintptr_t>(player));Run();
    Require(last.inventoryCancelSerial&&last.inventoryCancelHeld[0]==2&&last.inventoryCancelHeld[1]==1&&
        last.hand[0].ref==2&&last.hand[1].ref==1,"cancel publishes exact old hands without changing native ownership");
    // Cancel after native menu holstering must restore the exact right item.
    geometry.inventorySelecting=true;Put(engine,0xBC,std::uint8_t(1));Run();
    Slip(1,player);SetState(objects[0],nullptr,2,nullptr);
    CancelInventory(reinterpret_cast<std::uintptr_t>(player));
    geometry.inventorySelecting=false;Put(engine,0xBC,std::uint8_t(0));Run();
    Require(last.hand[1].ref==1&&last.hand[0].ref==2&&Get<int>(objects[0],0x4C)==1&&last.inventoryCancelHeld[1]==1,
        "cancel restores exact holstered right weapon and publishes its retained grip receipt");
    const auto inventoryDrops=drops;
    Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),2,1),"queue transfer over occupied right hand");Run();
    Require(!last.hand[0].ref&&last.hand[1].ref==2&&drops==inventoryDrops&&
        Get<std::uint32_t>(objects[0],0x58)==7&&Get<int>(objects[0],0x4C)==2,
        "inventory transfer stores concealable replaced item and moves exact source without cloning");
    Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),2,1),"same hand selection is valid");Run();
    Require(last.hand[1].ref==2&&drops==inventoryDrops,"same-hand selection preserves item");
    Require(QueueInventoryToggle(reinterpret_cast<std::uintptr_t>(player),2,0),"legacy close queues right-hand holster independently of grip hand");Run();
    Require(!last.hand[1].ref&&Get<int>(objects[1],0x4C)==2&&drops==inventoryDrops,"legacy close on held right item stows exact item without dropping");
    Require(QueueInventoryToggle(reinterpret_cast<std::uintptr_t>(player),2,0),"legacy close queues right-hand draw");Run();
    Require(last.hand[1].ref==2&&!last.hand[0].ref,"legacy empty right hand draws highlighted stored item");
    Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),2,0),"queue right-to-left transfer");Run();
    Require(last.hand[0].ref==2&&!last.hand[1].ref&&drops==inventoryDrops,"right-to-left selection preserves source");
    Require(QueueInventoryToggle(reinterpret_cast<std::uintptr_t>(player),2,0),"legacy selects exact item from left hand");Run();
    Require(last.hand[1].ref==2&&!last.hand[0].ref&&drops==inventoryDrops,"legacy selection transfers left item to right without cloning or dropping");
    Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),2,0),"restore left hand for following fixtures");Run();
    Require(!QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(otherPlayer),2,0),"foreign player cannot queue equipment");
    Slip(0,player);Slip(1,player);
    for(int h=0;h<2;++h){
        Add(inventory,nullptr,1);SetState(objects[0],nullptr,1,nullptr);Attach(h,player,1);
        Add(inventory,nullptr,2);SetState(objects[1],nullptr,2,nullptr);Run();const auto before=drops;
        Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),2,h),"queue replacement of small item in either hand");Run();
        Require(last.hand[h].ref==2&&drops==before&&Get<std::uint32_t>(objects[0],0x58)==7&&Get<int>(objects[0],0x4C)==2,
                "small inventory replacement stores the original exact item in either hand");Slip(h,player);
    }
    Add(inventory,nullptr,1);SetState(objects[0],nullptr,1,nullptr);Attach(0,player,1);
    Add(inventory,nullptr,2);SetState(objects[1],nullptr,1,nullptr);Attach(1,player,2);Run();
    InventoryPreview(reinterpret_cast<std::uintptr_t>(player),false);
    Slip(0,player);Slip(1,player);SetState(objects[0],nullptr,2,nullptr);SetState(objects[1],nullptr,2,nullptr);
    InventoryPreview(reinterpret_cast<std::uintptr_t>(player),true);Run();
    Require(last.hand[0].ref==1&&last.hand[1].ref==2,"inventory preview restores both original exact hands");
    CancelInventory(reinterpret_cast<std::uintptr_t>(player));Run();
    // A non-concealable replacement is released at the old hand, in either
    // hand, without moving the other held exact instance or cloning rows.
    Slip(0,player);Slip(1,player);
    Put(templates[0],0x4C,2);Put(templates[0],0x50,1);
    for(int h=0;h<2;++h){
        Add(inventory,nullptr,1);SetState(objects[0],nullptr,1,nullptr);Attach(h,player,1);
        Add(inventory,nullptr,2);SetState(objects[1],nullptr,2,nullptr);Run();
        const auto before=drops;
        Require(QueueInventoryEquip(reinterpret_cast<std::uintptr_t>(player),2,h),"queue replacement of large gun");Run();
        Require(last.hand[h].ref==2&&drops==before+1&&!Get<std::uint32_t>(objects[0],0x58)&&Get<int>(objects[0],0x4C)==1,
                "large inventory replacement drops instead of stowing");Slip(h,player);
    }
    Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    // Opening a carousel is a preview: native holster/hand migration must
    // restore the two exact pre-menu instances before selecting or canceling.
    Slip(0,player);Slip(1,player);Add(inventory,nullptr,1);SetState(objects[0],nullptr,1,nullptr);Attach(1,player,1);Run();
    InventoryPreview(reinterpret_cast<std::uintptr_t>(player),false);
    Slip(1,player);Attach(0,player,1);
    InventoryPreview(reinterpret_cast<std::uintptr_t>(player),true);Run();
    Require(!last.hand[0].ref&&last.hand[1].ref==1,"inventory preview reverses vanilla right-to-left migration");
    CancelInventory(reinterpret_cast<std::uintptr_t>(player));Run();

    // The two-hand carousel publishes one exact resume receipt, including
    // swaps and explicit releases, rather than overwriting its first choice.
    Slip(0,player);Slip(1,player);
    Add(inventory,nullptr,1);SetState(objects[0],nullptr,2,nullptr);
    Add(inventory,nullptr,2);SetState(objects[1],nullptr,2,nullptr);Run();
    const auto oldHelpType=Get<int>(templates[0],0x160);VRInventoryUI::Item helpItem{};
    Put(templates[0],0x160,6);
    Require(ReadInventoryItem(reinterpret_cast<std::uintptr_t>(player),1,helpItem)&&
            (helpItem.flags&VRInventoryUI::Firearm)&&!(helpItem.flags&VRInventoryUI::Optic),"firearm help does not guess an absent scope");
    Pointer(image+0x3A5000,0x2B0,image+0x10F440);Pointer(image+0x3A5000,0x2A8,image+0x10F450);Id(0x10F440,1);Id(0x10F450,1);
    Require(ReadInventoryItem(reinterpret_cast<std::uintptr_t>(player),1,helpItem)&&(helpItem.flags&VRInventoryUI::Optic),
            "scope help requires a verified native template query for the actual upgrade");
    Pointer(image+0x3A5000,0x2B0,nullptr);Pointer(image+0x3A5000,0x2A8,nullptr);
    Put(templates[0],0x160,0x28);
    Require(ReadInventoryItem(reinterpret_cast<std::uintptr_t>(player),1,helpItem)&&(helpItem.flags&VRInventoryUI::Melee),"knife help includes native trigger use");
    Put(templates[0],0x160,0x33);
    Require(ReadInventoryItem(reinterpret_cast<std::uintptr_t>(player),1,helpItem)&&!(helpItem.flags&(VRInventoryUI::Melee|VRInventoryUI::Firearm)),
            "syringe and mission item rows do not receive combat hints");
    Put(templates[0],0x160,oldHelpType);
    const std::uint32_t both[2]{1,2};const auto dualDrops=drops;
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),both,3),"queue two exact inventory selections");Run();
    Require(last.hand[0].ref==1&&last.hand[1].ref==2&&drops==dualDrops,"both carousel choices equip after resume without dropping either");
    geometry.resumeGripTracking=true;geometry.knownGrips=3;geometry.pressedGrips=2;
    geometry.utilitySequence=1;geometry.utilityOpen=true;Run();
    Require(!last.gameplay&&Get<std::uint32_t>(player,0x328)==1&&Get<std::uint32_t>(player,0x3A8)==2,
        "native map suppresses item actions even while native gameplay flags are still set");
    geometry.utilityOpen=false;geometry.utilityKnownGrips=geometry.utilityPressedGrips=1;Run();
    Require(last.hand[0].ref==1&&last.hand[1].ref==2&&(last.resumeProtectedHands&2),
        "map exit keeps the pressed left item and protects the right item until its first valid Grip sample");
    geometry.utilityKnownGrips=3;Run();
    Require(last.hand[0].ref==1&&!last.hand[1].ref&&!last.holstered[1].ref&&Get<int>(objects[1],0x4C)==2&&drops==dualDrops,
        "released Grip on map exit returns the exact short item to the inventory without using the shoulder");
    QuickInventory utilityWheel{};
    Require(ReadQuickInventory(reinterpret_cast<std::uintptr_t>(player),utilityWheel)&&
        std::any_of(utilityWheel.entries.begin(),utilityWheel.entries.end(),[](const auto& row){return row.item.ref==2;}),
        "item stowed on map exit is available in the wheel");
    geometry.resumeGripTracking=false;geometry.knownGrips=geometry.pressedGrips=0;
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),both,2),"queue the restored inventory item");Run();
    const std::uint32_t swap[2]{2,1};
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),swap,3),"queue exact hand swap");Run();
    Require(last.hand[0].ref==2&&last.hand[1].ref==1&&drops==dualDrops,"hand swap detaches transfer instances before replacing either hand");
    const std::uint32_t duplicate[2]{1,1};
    Require(!QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),duplicate,3),"same exact instance cannot be duplicated across both hands");
    const std::uint32_t releaseLeft[2]{0,1};
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),releaseLeft,1),"queue a left grip release inside inventory");Run();
    Require(!last.hand[0].ref&&last.hand[1].ref==1&&Get<int>(objects[1],0x4C)==2&&drops==dualDrops,
            "inventory release stows concealable item while retaining other exact hand");
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),both,3),"queue carousel reselection");Run();
    Put(templates[0],0x4C,2);Put(templates[0],0x50,1);Run();
    const std::uint32_t releaseLarge[2]{0,2};
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),releaseLarge,1),"queue release of non-concealable gun");Run();
    Require(!last.hand[0].ref&&last.hand[1].ref==2&&drops==dualDrops+1&&!Get<std::uint32_t>(objects[0],0x58)&&
            Get<int>(objects[0],0x4C)==1,"large weapon released in carousel follows native world drop instead of hiding in inventory");
    Put(templates[0],0x4C,1);Put(templates[0],0x50,0);Slip(0,player);Slip(1,player);Run();

    // Real native actions remain asynchronous; inventory ownership changes at
    // their callback, rather than before the put/draw clip has played.
    ConfigureInventoryAnimations(true);
    // Use the actual tiny E9 player thunk: Steam's translation intentionally
    // has no entry at legacy1EC320, so validating At(thunk) would reject it.
    Pointer(image+0x390E8C,0x410,image+0x1EC325);Jump(0x1EC325,image+0x11B940);Jump(0x11B940,reinterpret_cast<void*>(&InventoryAction));
    Add(inventory,nullptr,1);Add(inventory,nullptr,2);Attach(0,player,1);Attach(1,player,2);Run();
    for(int h=0;h<2;++h){
        std::uint32_t chosen[2]{1,2};chosen[h]=0;inventoryActions.clear();
        Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),chosen,1u<<h),"queue animated stow");Run();
        Require(inventoryActions.size()==1&&inventoryActions[0].first==5+h&&last.busy,"only changed hand queues its native put action");
        Require(last.hand[0].ref==1&&last.hand[1].ref==2,"queued animation does not preemptively detach the weapon");
        Run();Run();
        Require(last.busy&&InventoryAnimationPending(reinterpret_cast<std::uintptr_t>(player))&&inventoryActions.size()==1&&
            !Get<std::uintptr_t>(inventoryActionManager,4),"pre-dispatch native queue retains the hand lease across multiple ticks");
        const auto heldStates=states,heldSlips=slips;
        InventoryPreview(reinterpret_cast<std::uintptr_t>(player),false);
        InventoryPreview(reinterpret_cast<std::uintptr_t>(player),true);CancelInventory(reinterpret_cast<std::uintptr_t>(player));
        Require(states==heldStates&&slips==heldSlips&&InventoryAnimationPending(reinterpret_cast<std::uintptr_t>(player)),
            "menu preview/cancel cannot restore or detach a source leased to queued native Execute");
        CompleteInventoryActions();Run();Require(last.hand[h].ref==0&&last.hand[1-h].ref==std::uint32_t(2-h),"put callback preserves other hand");
        chosen[h]=1+h;inventoryActions.clear();
        Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),chosen,1u<<h),"queue animated draw");Run();
        Require(inventoryActions.size()==1&&inventoryActions[0].first==7+h&&inventoryActions[0].second==std::uint32_t(h+1),"draw targets exact selected instance and hand");
        CompleteInventoryActions();Run();Require(last.hand[0].ref==1&&last.hand[1].ref==2,"draw callback restores exact independent loadout");
    }
    const auto inventoryPlayer=reinterpret_cast<std::uintptr_t>(player);
    QuickInventory wristRing{};
    Require(ReadQuickInventory(inventoryPlayer,wristRing)&&wristRing.held[0]==1&&wristRing.held[1]==2&&
        wristRing.entries.size()>=2&&!wristRing.blockedMask,"nonmodal ring snapshots native owned items without a native inventory window");
    const std::uint32_t wristStow[]{0,2};
    ++wristRing.sceneEpoch;
    Require(!QueueQuickInventory(inventoryPlayer,wristRing,wristStow,1),"nonmodal selection from another scene cannot stow a live item");
    --wristRing.sceneEpoch;
    Put(templates[0],0x4C,2);Put(templates[0],0x50,1);
    Require(!QueueQuickInventory(inventoryPlayer,wristRing,wristStow,1),"stale wheel snapshot cannot silently conceal a long weapon");
    Require(ReadQuickInventory(inventoryPlayer,wristRing)&&(wristRing.blockedMask&1)&&
        std::any_of(wristRing.entries.begin(),wristRing.entries.end(),[](const auto& row){return row.item.ref==1&&!row.dropsToWorld;}),
        "a long firearm in the wheel needs an explicit return to the matching shoulder");
    Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    Require(ReadQuickInventory(inventoryPlayer,wristRing)&&QueueQuickInventory(inventoryPlayer,wristRing,wristStow,1,1),
        "Grip releases a short weapon held before the wheel opened back into the wheel");
    inventoryActions.clear();Run();
    Require(inventoryActions.empty()&&!last.hand[0].ref&&last.hand[1].ref==2&&Get<int>(objects[0],0x4C)==2,
        "wheel return preserves the exact native object and the other hand");
    Put(templates[0],0x4C,2);Put(templates[0],0x50,1);
    Pointer(image+0x3B7000,0x120,image+0xE7770);Put(outlineActor,0x9D9,std::uint8_t(4));Pointer(player,0x1050,outlineActor);
    Require(ReadQuickInventory(inventoryPlayer,wristRing)&&
        std::any_of(wristRing.entries.begin(),wristRing.entries.end(),[](const auto& row){
            return row.item.ref==1&&(row.item.flags&VRInventoryUI::TwoHanded)&&!(row.item.flags&VRInventoryUI::Equippable);})&&
        !QueueQuickInventory(inventoryPlayer,wristRing,both,1),
        "a restrained actor leaves the rifle visible without allowing a two-handed draw");
    Put(player,0x1050,std::uintptr_t(0));Put(outlineActor,0x9D9,std::uint8_t(0));
    Require(ReadQuickInventory(inventoryPlayer,wristRing)&&QueueQuickInventory(inventoryPlayer,wristRing,both,1),
        "the same rifle can be drawn from the wheel after releasing the shield");
    Run();
    Require(last.hand[0].ref==1&&last.hand[1].ref==2&&last.quickGripHands==3&&
        !last.inventoryCancelHeld[0]&&!last.inventoryCancelHeld[1]&&inventoryActions.empty(),
        "nonmodal draw gives both items back to physical Grip");
    Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    const int doseTemplateFields[]{Get<int>(templates[2],0x160),Get<int>(templates[2],0x4C),Get<int>(templates[2],0x50)};
    const int previousDoseState=Get<int>(objects[2],0x4C);
    const auto previousDoseOwner=Get<unsigned>(objects[2],0x58);
    Pointer(image+0x390E8C,0x430,image+0x205600);
    Prefix(0x205600,"83ec1053558be98a85241400005d5b83c410");
    Jump(0x205612,reinterpret_cast<void*>(&SelectDose));
    Put(templates[2],0x4C,0);Put(templates[2],0x50,0);
    Add(inventory,nullptr,3);Put(objects[2],0x4C,2);Put(templates[2],0x160,0x84);
    Require(ReadQuickInventory(inventoryPlayer,wristRing),"wheel includes authored inventory-only items");
    unsigned passive=0;while(passive<wristRing.entries.size()&&wristRing.entries[passive].item.ref!=3)++passive;
    Require(passive<wristRing.entries.size()&&wristRing.entries[passive].item.flags==0,"a document is visible without a hand or dose action");
    Put(templates[2],0x4C,1);Put(templates[2],0x160,0x99);
    Require(ReadQuickInventory(inventoryPlayer,wristRing)&&wristRing.entries[passive].item.flags==0,
        "a one-handed key template is visible without Grip");
    Put(templates[2],0x4C,0);
    for(const int type:{ItemPolicy::Painkillers,ItemPolicy::Adrenaline}){
        selectedDose=0;Add(inventory,nullptr,3);Put(objects[2],0x4C,2);Put(templates[2],0x160,type);
        Require(ReadQuickInventory(inventoryPlayer,wristRing),"wheel reads owned doses");
        unsigned dose=0;while(dose<wristRing.entries.size()&&wristRing.entries[dose].item.ref!=3)++dose;
        const unsigned h=type==ItemPolicy::Adrenaline?1:0;
        const unsigned bit=1u<<h;
        const std::uint32_t stowed[]{h?1u:0u,h?0u:2u},equipped[]{h?1u:3u,h?3u:2u};
        Require(dose<wristRing.entries.size()&&
            (wristRing.entries[dose].item.flags&(VRInventoryUI::SelfUse|VRInventoryUI::Equippable))==
                (VRInventoryUI::SelfUse|VRInventoryUI::Equippable)&&
            wristRing.entries[dose].item.type==type&&wristRing.entries[dose].item.name[0],
            "medicine appears as an item that can be equipped");
        Require(QueueQuickInventory(inventoryPlayer,wristRing,stowed,bit,bit),"free a hand for the dose");
        Run();
        Require(ReadQuickInventory(inventoryPlayer,wristRing)&&QueueQuickInventory(inventoryPlayer,wristRing,equipped,bit),
            "Grip queues the exact medicine for the chosen hand");
        Run();
        Require(last.hand[h].ref==3&&last.hand[1-h].ref==equipped[1-h]&&!selectedDose,
            "taking a dose preserves the other hand and does not consume it");
        const auto commandId=h?4903u:4901u;
        Request(Kind::UseDose,1-h,3,commandId);Run();
        Require(!accepted&&!selectedDose&&last.hand[h].ref==3,"opposite trigger cannot use a dose");
        Request(Kind::UseDose,h,3,commandId+1);Run();
        Require(accepted&&selectedDose==3&&!Get<unsigned>(player,h?0x3A8:0x328)&&
            Get<unsigned>(player,h?0x328:0x3A8)==equipped[1-h],
            "native self-use consumes the held dose and leaves the other hand equipped");
        Require(ReadQuickInventory(inventoryPlayer,wristRing)&&QueueQuickInventory(inventoryPlayer,wristRing,both,bit),
            "restore the original hand for the next fixture");
        Run();
    }
    Put(templates[2],0x160,doseTemplateFields[0]);Put(templates[2],0x4C,doseTemplateFields[1]);Put(templates[2],0x50,doseTemplateFields[2]);
    Put(objects[2],0x4C,previousDoseState);Put(objects[2],0x58,previousDoseOwner);
    inventoryActions.clear();const auto beforeQuickDrop=drops;
    Request(Kind::Stow,0,1,5001);requested.animateStow=true;requested.holsterSlot=0;Run();
    Require(accepted&&inventoryActions.size()==1&&inventoryActions[0].first==5&&
        last.hand[0].ref==1&&last.hand[1].ref==2&&InventoryAnimationPending(inventoryPlayer),
        "behind-head stow starts only the native left-hand put animation");
    CompleteInventoryActions();Run();
    Require(!last.hand[0].ref&&last.hand[1].ref==2&&Get<int>(objects[0],0x4C)==2&&drops==beforeQuickDrop,
        "animated shoulder release stores the exact item and preserves the other hand");
    Require(last.holstered[0].ref==1&&last.stored[0].ref!=1,"holstered weapon is offered only behind the head");
    captureHolster=true;Run();captureHolster=false;
    Require(!std::wcscmp(holsterCaption[0],L"Silverballer")&&!holsterCaption[1][0],
        "only the empty hand on the occupied shoulder side receives its own holster caption");
    Request(Kind::Stow,1,2,5002);requested.animateStow=true;requested.holsterSlot=0;Run();
    Require(accepted&&InventoryAnimationPending(inventoryPlayer),"the same holster admits a second exact item");
    CompleteInventoryActions();Run();
    Require(last.holstered[0].ref==2&&!last.hand[1].ref&&!last.holstered[1].ref,"holster returns the most recent item on that side");
    Request(Kind::Pickup,1,2,5003);Run();
    Require(accepted&&Get<unsigned>(player,0x3A8)==2,"draw newest exact item");
    Run();Require(last.holstered[0].ref==1,"drawing the newest item reveals the preceding one");
    Request(Kind::Pickup,0,1,5004);Run();
    Require(accepted&&Get<unsigned>(player,0x328)==1,"physical draw attaches the same stored weapon without an inventory window");
    Run();Require(!last.holstered[0].ref,"physical draw clears the exact holster slot");
    Require(Get<unsigned>(inventoryActionQueue,0x14)==1&&Get<unsigned>(inventoryActionFree,0x14)==1&&
        !InventoryAnimationPending(inventoryPlayer)&&!last.busy,
        "completed repeated put/get clips release input with allocated=1 and free=1, without clearing native queue storage");
    Put(inventoryActionFree,0x14,0u);Run();
    Require(InventoryAnimationPending(inventoryPlayer)&&last.busy&&!Get<std::uintptr_t>(inventoryActionManager,4),
        "a live queued slot still blocks before dispatch, even with no current action");
    Put(inventoryActionFree,0x14,1u);Run();
    Require(!InventoryAnimationPending(inventoryPlayer)&&!last.busy,
        "recycling the final queued slot restores gameplay input instead of leaving the inventory lease busy");
    Put(inventoryActionFree,0x14,2u);Require(InventoryAnimationPending(inventoryPlayer),"free count above allocated count fails closed");
    Put(inventoryActionFree,0x14,1u);Put(inventoryActionFree,0x18,3u);
    Require(InventoryAnimationPending(inventoryPlayer),"malformed FreeStack word width cannot authorize an idle queue");
    Put(inventoryActionFree,0x18,1u);Put(inventoryActionQueue,0x18,1u);
    Require(InventoryAnimationPending(inventoryPlayer),"malformed LINKREFTAB width fails closed");
    Put(inventoryActionQueue,0x18,3u);Pointer(inventoryActionManager,8,otherPlayer);
    Require(InventoryAnimationPending(inventoryPlayer),"queue owner must match the exact player");
    Pointer(inventoryActionManager,8,player);Pointer(inventoryActionManager,4,inventoryAction);
    Require(InventoryAnimationPending(inventoryPlayer),"a current native action blocks even when every storage slot is free");
    Pointer(inventoryActionManager,4,nullptr);Pointer(inventoryActionQueue,0x24,reinterpret_cast<void*>(1));
    Require(InventoryAnimationPending(inventoryPlayer),"unreadable FreeStack metadata fails closed");
    Pointer(inventoryActionQueue,0x24,inventoryActionFree);
    Require(!InventoryAnimationPending(inventoryPlayer),"restored valid empty queue metadata releases the read-only gate");
    const std::uint32_t hideLeft[2]{0,2};inventoryActions.clear();
    Require(QueueInventoryHands(inventoryPlayer,hideLeft,1),"queue initial left put");Run();
    Require(QueueInventoryHands(inventoryPlayer,swap,3),"queue intermediate choice while a put awaits native dispatch");
    Require(QueueInventoryHands(inventoryPlayer,both,1),"queue newer left draw while old put has not dispatched");Run();Run();
    Require(inventoryActions.size()==1&&last.hand[0].ref==1,"new selection waits without instant fallback during the old clip lease");
    CompleteInventoryActions();Run();
    Require(inventoryActions.size()==2&&inventoryActions[1].first==7&&!last.hand[0].ref&&last.hand[1].ref==2,
        "deferred selection rebases after old put, then queues its exact draw");
    CompleteInventoryActions();Run();Require(last.hand[0].ref==1&&last.hand[1].ref==2,"deferred latest selection completes without losing either instance");
    // Replace two unrelated hands: finish left put+draw before starting right.
    const auto savedThirdHands=Get<int>(templates[2],0x4C),savedThirdSize=Get<int>(templates[2],0x50);
    Put(templates[2],0x4C,1);Put(templates[2],0x50,0);Add(inventory,nullptr,3);Put(objects[2],0x4C,2);
    freshAlive[0]=true;Object(objects[3],0x3AF000,0x340260,0x100);Put(objects[3],0x50,12u);Put(objects[3],0x4C,2);poses[3]=Pose(20);Add(inventory,nullptr,4);
    const std::uint32_t replacement[2]{3,4};inventoryActions.clear();
    Require(QueueInventoryHands(inventoryPlayer,replacement,3),"queue both independent replacements");Run();
    for(unsigned n=0;n<3;++n){Require(inventoryActions.size()==n+1,"one native action is leased at a time");CompleteInventoryActions();Run();}
    Require(inventoryActions.size()==4&&inventoryActions[0].first==5&&inventoryActions[1].first==7&&
        inventoryActions[2].first==6&&inventoryActions[3].first==8,"left put and draw finish before right put and draw");
    CompleteInventoryActions();Run();Require(last.hand[0].ref==3&&last.hand[1].ref==4,"both serialized replacements complete");
    Slip(0,player);Slip(1,player);RemoveInventory(3);RemoveInventory(4);freshAlive[0]=false;
    Put(objects[2],0x58,0u);Put(objects[2],0x4C,1);Put(templates[2],0x4C,savedThirdHands);Put(templates[2],0x50,savedThirdSize);
    Put(objects[0],0x4C,1);Put(objects[1],0x4C,1);Attach(0,player,1);Attach(1,player,2);Run();
    inventoryActions.clear();Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),swap,3),"queue animated hand swap");Run();
    Require(inventoryActions.empty()&&last.hand[0].ref==2&&last.hand[1].ref==1&&!InventoryAnimationPending(reinterpret_cast<std::uintptr_t>(player)),
        "already-held exact instances swap immediately without queuing any native put/get clip");
    Require(QueueInventoryEquip(inventoryPlayer,1,0),"select exact item already in the opposite occupied hand");Run();
    Require(inventoryActions.empty()&&last.hand[0].ref==1&&!last.hand[1].ref,
        "opposite-hand inventory selection transfers immediately instead of animating a detached put source");
    ConfigureInventoryAnimations(false);inventoryActions.clear();Slip(0,player);Slip(1,player);Run();

    // No swing is required for placement. Mesh roots and native bodies must
    // agree after the actor sweep and after deferred body registration too.
    Put(templates[0],0x160,2);Put(templates[0],0x4C,1);Put(pickupAction,0x48,0u);
    Slip(0,player);Slip(1,player);
    std::uint64_t releaseId=6000;
    for(int hand=0;hand<2;++hand){
        Add(inventory,nullptr,1);Attach(hand,player,1);Run();
        auto rendered=geometry.wristWorld[hand];rendered.position[0]+=7;rendered.position[1]+=9;rendered.position[2]+=21;
        const float rotation[9]{1,0,0,0,1,0,0,0,-1};std::memcpy(rendered.basis,rotation,36);
        geometry.heldWorld[hand]=rendered;geometry.heldRef[hand]=1;
        const auto impulses=velocities,resets=bodyResets;const auto captures=Snapshot().renderReleases;
        InteractionGame::ConfigureThrows(false,100,.12f,14,2.2f);
        Request(Kind::Drop,hand,1,releaseId++);requested.releaseOffset[0]=-20;Run();
        Require(accepted&&velocities==impulses&&bodyResets==resets+1&&Snapshot().renderReleases==captures+1,
            "stationary release synchronizes the body even with assisted throwing disabled");
        Require(std::memcmp(poses[0].position,rendered.position,12)==0&&std::memcmp(poses[0].basis,rendered.basis,36)==0&&
                std::memcmp(physicalPoses[0].position,rendered.position,12)==0&&std::memcmp(physicalPoses[0].basis,rendered.basis,36)==0,
            "both hands release the exact rendered attachment rotation/position, not the wrist or a second offset");
        poses[0]=physicalPoses[0];Run();
        Require(std::memcmp(poses[0].position,rendered.position,12)==0,"next physics update cannot pull the mesh back to the actor");
        geometry.heldWorld[hand]={};geometry.heldRef[hand]=0;
    }
    for(bool caught:{false,true}){
        Add(inventory,nullptr,1);Attach(1,player,1);Run();bodyReady=false;
        const auto resets=bodyResets;const auto released=geometry.wristWorld[1];
        Request(Kind::Drop,1,1,releaseId++);requested.throwMotion=false;Run();
        Require(accepted&&bodyResets==resets,"release accepts a temporarily missing collision body");
        if(caught){Add(inventory,nullptr,1);Attach(1,player,1);}
        bodyReady=true;Run();
        Require(bodyResets==resets+(caught?0:1),"deferred pose applies once and never replays on a reacquired instance");
        if(!caught)Require(std::memcmp(physicalPoses[0].position,released.position,12)==0,"delayed native body starts at the stationary release position");
        Run();Require(bodyResets==resets+(caught?0:1),"completed release cannot freeze an already falling body");
    }
    const auto savedRoot=Get<std::uintptr_t>(player,4);
    const auto transportPose=Pose(0);std::memcpy(actorRoot,transportPose.basis,36);Pointer(player,4,actorRoot);
    Pointer(elevator,4,elevatorGeometry);std::memcpy(elevatorGeometry,transportPose.basis,36);Put(player,0x1374,90u);
    const auto beforeTransportGeometry=geometry;
    for(bool nativeCarrier:{false,true})for(float direction:{-1.f,1.f}){
        Add(inventory,nullptr,1);Attach(1,player,1);
        Put(physics,0xEC,nativeCarrier?90u:0u);
        const float initialY=Get<float>(actorRoot,0x28);
        // Moving actor root, fixed local hand: native drop/reset must inherit
        // the elevator's world velocity rather than pinning the object in air.
        for(unsigned i=0;i<5;++i){const float delta=direction*2.f*i;
            // Real game snapshots move the body, head and palms with the car.
            geometry=beforeTransportGeometry;geometry.bodyWorld.position[1]+=delta;geometry.headWorld.position[1]+=delta;
            for(unsigned h=0;h<2;++h){geometry.wristWorld[h].position[1]+=delta;if(geometry.pickupWorld[h].valid)geometry.pickupWorld[h].position[1]+=delta;}
            Put(actorRoot,0x28,initialY+delta);Put(elevatorGeometry,0x28,initialY+delta);Sleep(20);Run();}
        Request(Kind::Drop,1,1,releaseId++);requested.throwMotion=false;Run();
        Require(accepted&&(nativeCarrier?lastVerticalDisplacement==0:direction*lastVerticalDisplacement>.05f),
            "release inherits vertical transport once, without doubling a native elevator attachment");
        geometry=beforeTransportGeometry;Put(actorRoot,0x28,initialY);Sleep(110);Run();
    }
    Put(physics,0xEC,0u);Put(player,0x1374,0u);
    Pointer(player,4,reinterpret_cast<void*>(savedRoot));
    Add(inventory,nullptr,1);Attach(1,player,1);Run();
    // A stale render receipt must not move a different held item.
    geometry.heldRef[1]=12345;geometry.heldWorld[1]=Pose(99);
    Request(Kind::Drop,1,1,releaseId++);requested.throwMotion=false;Run();
    Require(accepted&&std::memcmp(poses[0].position,geometry.wristWorld[1].position,12)==0,"foreign render REF falls back to the current solved wrist");
    geometry.heldRef[1]=0;geometry.heldWorld[1]={};
    Add(inventory,nullptr,1);Attach(1,player,1);Run();
    const float extents[3]{2,3,4};std::memcpy(baseGeom+0x40,extents,12);
    horizontalSurface=true;tabletopHeight=geometry.wristWorld[1].position[1]-1.5f;
    const auto beforeGentleVelocity=velocities;Request(Kind::Drop,1,1,releaseId++);Run();
    Require(accepted&&velocities==beforeGentleVelocity&&std::fabs(poses[0].position[1]-geometry.wristWorld[1].position[1]-2)<.001f&&
        poses[0].position[0]==geometry.wristWorld[1].position[0]&&poses[0].position[2]==geometry.wristWorld[1].position[2],
        "a stationary item overlapping the table by 1.5 cm clears it by 0.5 cm without actor sweep or lateral teleport");
    horizontalSurface=false;std::memset(baseGeom+0x40,0,12);
    Put(player,0x328,std::uint32_t(0));Put(player,0x3A8,std::uint32_t(0));
    invCount=1;invRefs[0]=1;SyncInventory();
    Put(objects[0],0x58,std::uint32_t(7));Put(objects[0],0x4C,2);
    Put(templates[0],0x160,0x28);Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    Put(objects[2],0x50,std::uint32_t(11));Put(objects[2],0x58,std::uint32_t(0));Put(objects[2],0x4C,1);
    Id(0x340130,0x110);
    poses[2]=Pose(15);Put(pickupAction,0x48,std::uint32_t(5));Run();
    bool lockedKnife=false;for(std::size_t i=0;i<last.candidateCount;++i)lockedKnife|=last.candidates[i].ref==3;
    Require(!lockedKnife,"hard-disabled duplicate knife stays unavailable");
    Put(pickupAction,0x48,std::uint32_t(3));Run();
    bool duplicateKnife=false;for(std::size_t i=0;i<last.candidateCount;++i)duplicateKnife|=last.candidates[i].ref==3;
    Require(duplicateKnife,"physical knife remains selectable when native duplicate action is hidden but exact twin is owned");
    Request(Kind::Pickup,1,3,releaseId++);Run();
    Require(accepted&&Get<std::uint32_t>(player,0x3A8)==3&&invCount==2&&Get<std::uint32_t>(objects[0],0x58)==7&&
        Get<std::uint32_t>(objects[2],0x58)==7,"second knife keeps both exact native inventory references without merging or deleting the stored knife");
    Pointer(image+0x3A2000,0x298,image+0x10EDD0);
    DamageFrom(3);
    Run();Request(Kind::Stow,1,3,releaseId++);requested.storagePocket=1;Run();
    Require(accepted&&invCount==1&&!deleted[2]&&!convertedDeletes&&Get<int>(objects[0],0x4C)==2,"stowing an identical knife retains one inventory entry without deleting its damage history object");
    RequireRetiredDamageWeapon(3);
    Put(objects[0],0x4C,1);Attach(0,player,1);Run();
    Request(Kind::Stow,0,1,releaseId++);requested.storagePocket=0;Run();Require(accepted,"first knife explicitly occupies the left pocket shortcut");
    // Repeated melee pickups can be held, but storage does not add duplicate rows.
    Id(0x340120,0x110);
    Pointer(image+0x3A1000,0x298,image+0x10EDD0);
    Put(objects[1],0x50,11u);Put(objects[1],0x4C,1);Add(inventory,nullptr,2);Attach(1,player,2);Run();
    DamageFrom(2);Request(Kind::Stow,1,2,releaseId++);requested.storagePocket=1;Run();Require(accepted&&invCount==1&&!deleted[1],"another identical melee copy does not add another inventory row");
    RequireRetiredDamageWeapon(2);
    Run();Require(!last.stored[1].ref&&last.stored[0].ref==1,"pockets cannot retain a retired unlisted duplicate reference");
    RemoveInventory(2);Put(objects[1],0x58,0u);
    deleted[1]=deleted[2]=false;convertedDeletes=0;Add(inventory,nullptr,3);
    // Storing an identical firearm credits only its loaded cartridges.
    Put(pickupAction,0x48,0u);Put(templates[0],0x160,0xA);
    Pointer(image+0x3A2000,0x298,image+0x10EDD0);
    Object(ammoItem,0x3B3000,0x340230,0x120);Object(ammoStack,0x3B3000,0x340230,0x120);Put(ammoStack,0x58,7u);Object(ammoTemplate,0x3B4000,0x340240,0x200);
    Pointer(image+0x3B3000,0x2B8,image+0x307DC0);Pointer(image+0x3B4000,0x264,image+0x10E950);
    Pointer(image+0x3B3000,0x298,image+0x10EDD0);
    Put(objects[0],0x90,31u);Put(objects[2],0x90,31u);Put(objects[2],0x94,5);
    Put(objects[1],0x90,31u);Put(objects[1],0x94,4);Put(objects[1],0x4C,2);
    Add(inventory,nullptr,2);
    Put(objects[2],0xA1,static_cast<unsigned char>(0));Put(objects[2],0xA2,static_cast<unsigned char>(0));
    Put(objects[2],0x4C,1);Attach(1,player,3);Run();DamageFrom(3);const int oldReserve=pistolReserve;
    Put(objects[2],0xA3,static_cast<unsigned char>(1));
    Request(Kind::Stow,1,3,releaseId++);requested.storagePocket=1;Run();
    Require(!accepted&&!convertedDeletes&&pistolReserve==oldReserve&&Get<unsigned>(player,0x3A8)==3,
        "active native firing cannot destroy a duplicate or credit ammunition");
    Put(objects[2],0xA3,static_cast<unsigned char>(0));
    Run();Request(Kind::Stow,1,3,releaseId++);requested.storagePocket=1;Run();
    Require(accepted&&!convertedDeletes&&!deleted[2]&&invCount==3&&invRefs[0]==1&&pistolReserve==oldReserve+5,
        "stowing a third firearm transfers magazine/chamber once and keeps two exact receivers");
    RequireRetiredDamageWeapon(3);Run();Require(pistolReserve==oldReserve+5,"later ticks cannot credit an unlisted retired weapon again");
    deleted[2]=false;Put(objects[2],0x94,4);Put(objects[2],0x4C,1);Add(inventory,nullptr,3);
    Put(templates[0],0x160,2);Attach(1,player,3);Run();
    Run();Request(Kind::Stow,1,3,releaseId++);requested.storagePocket=1;Run();
    Require(accepted&&!deleted[2]&&invCount==3&&pistolReserve==oldReserve+9,"the third Silverballer contributes its cartridges");
    Put(templates[0],0x160,0xA);Put(templates[0],0x4C,2);Put(templates[0],0x50,1);
    Put(objects[2],0x94,0);Put(objects[2],0x4C,1);Add(inventory,nullptr,3);Attach(1,player,3);Run();
    const auto ammoFactories=factoryCalls;
    Request(Kind::Stow,1,3,releaseId++);requested.storagePocket=1;Run();
    Require(!accepted&&!deleted[2]&&!convertedDeletes&&pistolReserve==oldReserve+9&&ammoFactories==factoryCalls&&Get<unsigned>(player,0x3A8)==3,
        "even an empty duplicate long gun cannot be hidden or consumed by pouch storage");
    // All inventory exits use the same storage policy as physical pockets.
    requested={};Put(templates[0],0x4C,1);Put(templates[0],0x50,0);Run();
    const int reserveAfterCleanup=oldReserve+9;
    Require(QueueInventoryToggle(reinterpret_cast<std::uintptr_t>(player),3,1),"queue legacy inventory holster of an empty duplicate");Run();
    Require(!deleted[1]&&!deleted[2]&&!deleted[0]&&!convertedDeletes&&pistolReserve==reserveAfterCleanup&&
        ammoFactories==factoryCalls&&!last.hand[1].ref&&invCount==3,
        "inventory close removes an empty third copy without crediting ammunition");
    RequireRetiredDamageWeapon(3);
    Put(objects[2],0x94,5);Put(objects[2],0x4C,1);Add(inventory,nullptr,3);Attach(0,player,3);Run();
    const std::uint32_t emptyHands[2]{};
    DamageFrom(3);Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),emptyHands,1),"queue grip-inventory duplicate storage");Run();
    Require(!deleted[2]&&!convertedDeletes&&pistolReserve==reserveAfterCleanup+5&&!last.hand[0].ref,
        "grip inventory close credits exact loaded cartridges and removes the duplicate row");
    RequireRetiredDamageWeapon(3);
    Put(objects[2],0x94,7);Put(objects[2],0x4C,1);Add(inventory,nullptr,3);Attach(1,player,3);Run();
    DamageFrom(3);ConfigureInventoryAnimations(true);inventoryActions.clear();
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),emptyHands,2),"queue authored inventory duplicate storage");Run();
    Require(inventoryActions.size()==1&&inventoryActions[0].first==6&&!deleted[2]&&pistolReserve==reserveAfterCleanup+5,
        "authored storage retains the exact source and cartridges until its put callback");
    CompleteInventoryActions();Run();
    Require(!deleted[2]&&!convertedDeletes&&pistolReserve==reserveAfterCleanup+12&&!last.hand[1].ref,
        "authored put completion applies the same one-time native ammo merge");
    RequireRetiredDamageWeapon(3);Run();Require(pistolReserve==reserveAfterCleanup+12,"completed native action cannot credit its retired source again");
    ConfigureInventoryAnimations(false);inventoryActions.clear();
    const auto savedOldCount=Get<int>(objects[0],0x94);
    const auto savedReserve=pistolReserve;
    Put(objects[0],0x94,2);Put(objects[0],0x4C,2);
    deleted[1]=false;Put(objects[1],0x94,7);Put(objects[1],0x4C,1);Add(inventory,nullptr,2);Attach(1,player,2);Run();
    Request(Kind::Stow,1,2,releaseId++);requested.animateStow=true;requested.holsterSlot=1;Run();Require(accepted,"stow a matching loaded weapon behind the head");
    Run();
    Require(last.holstered[1].ref==2&&std::find(invRefs,invRefs+invCount,1u)!=invRefs+invCount&&pistolReserve==savedReserve&&Get<int>(objects[1],0x94)==7,
        "the holster retains a second exact weapon without consuming its magazine");
    Request(Kind::Pickup,1,2,releaseId++);Run();
    Require(accepted&&Get<unsigned>(player,0x3A8)==2&&Get<int>(objects[1],0x94)==7,"drawing the replacement keeps its loaded magazine");
    Slip(1,player);RemoveInventory(2);Add(inventory,nullptr,1);Put(objects[0],0x94,savedOldCount);pistolReserve=savedReserve;
    // Matching numeric type and ammo are insufficient to discard a variant.
    deleted[1]=false;Put(objects[1],0x50,12u);Put(templates[1],0x160,0xA);Put(templates[1],0x4C,1);Put(templates[1],0x50,0);
    Put(objects[1],0x94,2);Put(objects[1],0x4C,1);Add(inventory,nullptr,2);Attach(1,player,2);Run();
    Require(QueueInventoryToggle(reinterpret_cast<std::uintptr_t>(player),2,1),"queue storage of distinct native weapon template");Run();
    Require(!deleted[1]&&!convertedDeletes&&pistolReserve==reserveAfterCleanup+12&&Get<int>(objects[1],0x4C)==2,
        "different weapon variants with the same type remain separate exact items");
    Put(objects[1],0x50,11u);Put(objects[1],0x4C,1);Attach(1,player,2);Run();
    // Actual fiber wire contains one folded ground plus THREE active sibling
    // parts. A native activation must replace the folded mesh, not add a
    // second string; leaving readiness restores exactly the leased hide bit.
    captureWire=true;wantWire=true;requested={};Put(templates[0],0x160,38);
    Object(wireGroundObject,0x3B8000,0x340200,0x300);Pointer(wireGroundObject,4,wireGroundGeometry);
    Pointer(image+0x3B8000,0xA8,image+0xE69C0);Pointer(objects[1],0x124,wireGroundObject);
    Pointer(image+0x390E8C,0x12C,image+0xE77C0);Object(engine,0x3B9000,0x340210,0x300);
    Pointer(image+0x3B9000,0x78,image+0x5EE90);Put(wireGroundGeometry,0x3C,unsigned{0x3100082});
    const char* wireNames[]{"Ground01","WireActive_Part_01","HandleActive_Part_Left_01","HandleActive_Part_Right_01"};
    Pointer(objects[1],0x3C,wireGroundGeometry);Pointer(locatorPool,0xC,wireGeometries);Put(locatorPool,4,0x70u);Put(locatorPool,8,4u);
    for(unsigned i=0;i<4;++i){Pointer(wireGeometries[i],0x50,baseGeom);Pointer(wireGeometries[i],0x6C,const_cast<char*>(wireNames[i]));
        Put(wireGeometries[i],0x5E,std::uint16_t(i<3?i+2:0));
        if(i){Pointer(wireParts[i-1],0,image+0x3B8000);Pointer(wireParts[i-1],4,wireGeometries[i]);Pointer(wireGeometries[i],0x60,wireParts[i-1]);}
        else Pointer(wireGeometries[i],0x60,wireGroundObject);}
    Run();Run();Require(nativeWire&&wireOn==1&&!wireOff&&!wireComponentLookups&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100882,
        "native ready wire activates once and hides only the folded ground, preserving active handles");
    Put(engine,0xBC,std::uint8_t(1));wantWire=false;Run();
    Require(!wireOff&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100882,
        "inventory pause cannot restore folded wire while native prepared parts await safe deactivation");
    Put(engine,0xBC,std::uint8_t(0));
    wantWire=false;Run();Require(!nativeWire&&wireOff==1&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100082,
        "releasing the support grip restores the folded mesh and deactivates native prepared parts once");
    Pointer(wireGeometries[3],0x6C,const_cast<char*>("Missing"));wantWire=true;Run();Require(!nativeWire&&wireOn==1&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100082,
        "missing active asset keeps the folded mesh visible without partially activating other handles");
    Pointer(wireGeometries[3],0x6C,const_cast<char*>(wireNames[3]));Run();Require(nativeWire&&wireOn==2,"restored native child geometry prepares again");
    // The game's attack owns its wire message lifecycle. Releasing GRIP in
    // that animation must not re-enable the old folded wire beside its string.
    unsigned char wireManager[8]{},wireAction[0x20]{};const auto previousManager=Get<std::uintptr_t>(player,0x17C);
    Pointer(wireManager,4,wireAction);Pointer(wireAction,0,image+NativeMeleeAction::GarroteTable);
    Put(wireAction,4,0x10000007u);Pointer(wireAction,8,player);Pointer(player,0x17C,wireManager);
    const auto attackOn=wireOn,attackOff=wireOff;wantWire=false;Run();Run();
    Require(last.busy&&nativeWire&&wireOn==attackOn&&wireOff==attackOff&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100882,
        "owned stock strangulation retains only active handles/string after both grips release");
    Pointer(player,0x17C,reinterpret_cast<void*>(previousManager));Run();
    Require(!nativeWire&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100082,"attack completion restores only the leased folded-mesh hide bit");
    // Existing Hidden/Invisible flags belong to the game. A lease may clear
    // only the Hidden bit which this mod added, preserving every other bit.
    Put(wireGroundGeometry,0x3C,0x3102882u);wantWire=true;Run();wantWire=false;Run();
    Require(Get<unsigned>(wireGroundGeometry,0x3C)==0x3102882u,"preexisting Hidden and Invisible bits survive wire preparation");
    Put(wireGroundGeometry,0x3C,0x3102082u);wantWire=true;Run();wantWire=false;Run();
    Require(Get<unsigned>(wireGroundGeometry,0x3C)==0x3102082u,"native Invisible remains unchanged when our separate Hidden lease ends");
    Put(wireGroundGeometry,0x3C,0x3100082u);wantWire=true;Run();
    Pointer(wireGeometries[2],0x50,physics);const auto beforeAssetLossOff=wireOff;Run();
    Require(!nativeWire&&wireOff==beforeAssetLossOff+1&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100082,
        "a foreign child cannot keep prepared native parts or a folded-mesh hide lease");
    Pointer(wireGeometries[2],0x50,baseGeom);Put(wireGeometries[3],0x5E,std::uint16_t(1));Run();
    Require(!nativeWire&&Get<unsigned>(wireGroundGeometry,0x3C)==0x3100082,"cyclic geometry siblings fail closed without scene traversal");
    Put(wireGeometries[3],0x5E,std::uint16_t(0));
    Run();Require(nativeWire,"prepare the wire before inventory put");
    const auto beforePutOff=wireOff;
    ConfigureInventoryAnimations(true);
    const std::uint32_t putWire[2]{last.hand[0].ref,0};
    Require(QueueInventoryHands(reinterpret_cast<std::uintptr_t>(player),putWire,2),"queue put for the prepared fiber wire");
    wantWire=false;Run();
    Require(!last.hand[1].ref&&Get<int>(objects[1],0x4C)==2&&wireOff==beforePutOff+1,
        "storing the wire detaches it and folds its active geometry before the next item can be drawn");
    ConfigureInventoryAnimations(false);captureWire=false;
    // Native-menu reach applies to one exact REF/scene/hand receipt only.
    captureWire=false;Slip(0,player);Slip(1,player);RemoveInventory(1);RemoveInventory(2);
    deleted[0]=false;Put(objects[0],0x50,11u);Put(objects[0],0x58,0u);Put(objects[0],0x4C,1);Put(pickupAction,0x48,0u);poses[0]=Pose(290);
    Run();Request(Kind::Pickup,0,1,90000);Run();Require(!accepted,"ordinary grip cannot acquire distant menu item");
    const auto menuPlayer=reinterpret_cast<std::uintptr_t>(player),object=reinterpret_cast<std::uintptr_t>(objects[0]);
    Require(!QueueMenuPickup(reinterpret_cast<std::uintptr_t>(otherPlayer),object,0,0),"menu receipt rejects another player");
    Require(QueueMenuPickup(menuPlayer,object,0,0),"exact world item queues through native menu");
    Request(Kind::Pickup,0,1,90001);Run();Require(accepted&&Get<std::uint32_t>(player,0x328)==1,"menu acquisition equips exact item in selected hand");Run();
    Request(Kind::Drop,0,1,90002);Run();Require(accepted,"menu item releases through normal native world drop");
    poses[0]=Pose(290);Run();Request(Kind::Pickup,0,1,90003);Run();Require(!accepted,"consumed menu receipt cannot extend later grip reach");
    TrackCaseTake(menuPlayer,object);Run();
    Require(!last.quickGripHands,"case selection alone does not claim an empty hand");
    Add(inventory,nullptr,1);Put(objects[0],0x4C,1);Attach(1,player,1);Run();
    Require(last.hand[1].ref==1&&(last.quickGripHands&2),"the exact native case attachment is claimed by its receiving Grip");
    Request(Kind::Drop,1,1,90004);Run();Require(accepted,"the case attachment releases through native world drop");
    Run();Require(!last.quickGripHands,"the case receipt is consumed once");
    const int oldCaseType=Get<int>(templates[0],0x160);
    Put(templates[0],0x160,96);
    Add(inventory,nullptr,1);SetState(objects[0],nullptr,1,nullptr);Attach(0,player,1);
    geometry.resumeGripTracking=true;geometry.actionBusy=true;geometry.knownGrips=0;Run();
    geometry.actionBusy=false;Run();
    Require(last.hand[0].ref==1&&(last.resumeProtectedHands&1),"missing Grip data does not release a case at resume");
    geometry.knownGrips=3;Run();
    Require(!last.hand[0].ref&&last.holstered[0].ref==1&&Get<int>(objects[0],0x4C)==2,"open left Grip stows the case on the left shoulder");
    QuickInventory caseWheel{};
    Require(ReadQuickInventory(menuPlayer,caseWheel)&&std::any_of(caseWheel.entries.begin(),caseWheel.entries.end(),[](const auto& row){
        return row.item.ref==1&&(row.item.flags&VRInventoryUI::Equippable);
    }),"the exact holstered case is available in the wrist inventory");
    const std::uint32_t drawCase[2]{1,0};
    Require(QueueQuickInventory(menuPlayer,caseWheel,drawCase,1),"the case is equippable through the wheel");Run();
    Require(last.hand[0].ref==1&&!last.holstered[0].ref,"drawing the case consumes its shoulder slot");
    geometry.actionBusy=true;Run();geometry.actionBusy=false;geometry.pressedGrips=1;Run();
    Require(last.hand[0].ref==1,"holding Grip through an authored action keeps the case in hand");
    const auto beforeBriefingDrops=drops;
    geometry.utilitySequence=2;geometry.utilityKnownGrips=3;geometry.utilityPressedGrips=0;Run();
    Require(!last.hand[0].ref&&last.holstered[0].ref==1&&Get<int>(objects[0],0x4C)==2&&drops==beforeBriefingDrops,
        "briefing observed between game ticks stows the exact bulky item on the shoulder using the latched release");
    geometry.resumeGripTracking=false;geometry.knownGrips=geometry.pressedGrips=0;
    Put(templates[0],0x160,oldCaseType);
    Slip(0,player);Slip(1,player);RemoveInventory(1);deleted[0]=false;
    Put(objects[0],0x50,11u);Put(objects[0],0x58,0u);Put(objects[0],0x4C,1);
    Id(0x340110,0x100); // Darts derives from general ZHM3Item, not ZItemWeapon.
    Put(templates[0],0x160,310);Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    poses[0]=geometry.wristWorld[0];Run();
    Request(Kind::Pickup,0,1,90005);Run();
    Require(!accepted&&!dartNotifications&&!CollectSceneAmmo(menuPlayer,1),
        "mission Darts cannot skip the physical grip or collect without a receipt");
    // General mission items follow this same completion without a type/name
    // exception. Inventory-only acquisition leaves both physical hands alone.
    unsigned missionCommand=90006;
    for(unsigned type:{0x150u,0x151u}){
        Slip(0,player);RemoveInventory(1);deleted[0]=false;
        const bool held=type==0x150u;
        Put(objects[0],0x58,0u);Put(objects[0],0x4C,1);Put(templates[0],0x160,type);Put(templates[0],0x4C,held?1:0);
        poses[0]=geometry.wristWorld[0];Run();const auto completed=itemCompletions,notified=pickupNotifications,attached=attachments;
        if(held){failAttach=true;Request(Kind::Pickup,0,1,missionCommand++);Run();failAttach=false;
            Require(!accepted&&itemCompletions==completed,"failed physical pickup never emits native mission completion");}
        Request(Kind::Pickup,0,1,missionCommand++);Run();
        Require(accepted&&itemCompletions==completed+1&&pickupNotifications==notified+1&&attachments==attached+(held?2:0),
            "held and inventory-only mission items complete native ItemWatch protocol once after ownership");
        Run();Run();Require(itemCompletions==completed+1,"owned mission item never replays its completion while idle");
    }
    expectedOfferRounds=0;ammoOfferResult=SceneAmmoBridge::Offered::Held;
    SetSceneAmmoOfferForTests(OfferAmmo);
    for(int type:{0x91,0xB7,0xA1,0xFF,0x100,0x136}){
        RemoveInventory(1);deleted[0]=false;
        Put(objects[0],0x58,0u);Put(objects[0],0x4C,1);
        Put(templates[0],0x160,type);Put(templates[0],0x4C,1);
        poses[0]=geometry.wristWorld[0];Run();
        const auto notified=itemCompletions,carriedAdds=adds,carriedAttachments=attachments;
        Require(GripOnlyWorldPickup(object)&&!QueueMenuPickup(menuPlayer,object,0,0),
            "world collectible is gripped and cannot queue a native menu pickup");
        Require(!CollectSceneAmmo(menuPlayer,1),"cannot collect a collectible that has no grip receipt");
        Request(Kind::Pickup,0,1,missionCommand++);Run();
        Require(accepted&&adds==carriedAdds&&itemCompletions==notified&&!Get<std::uint32_t>(objects[0],0x58),
            "keys, evidence and mission supplies stay in the scene while gripped");
        Put(pickupAction,0x48,4u); // The pickup action can disappear while it follows the wrist.
        const int holster=type==ItemPolicy::FireLighter?1:-1;
        Require(CollectSceneAmmo(menuPlayer,1,holster)&&itemCompletions==notified+1&&adds==carriedAdds+1&&attachments==carriedAttachments,
            "release stores the exact collectible and runs its mission action once");
        if(holster>=0){Run();Require(last.holstered[holster].ref==1,"a small scene collectible stays available at the chosen holster");}
        Require(!CollectSceneAmmo(menuPlayer,1)&&itemCompletions==notified+1,
            "a second release cannot store the same collectible again");
        Put(pickupAction,0x48,0u);
    }
    Run();Run();
    Require(dartNotifications==1&&Snapshot().dartPickupNotifications==1,"released Darts complete the native mission exactly once");
    SetSceneAmmoOfferForTests(nullptr);expectedOfferRounds=12;Put(templates[0],0x160,0x151);Put(templates[0],0x4C,0);
    for(bool remove:{false,true}){
        RemoveInventory(1);deleted[0]=false;Put(objects[0],0x58,0u);Put(objects[0],0x4C,1);poses[0]=geometry.wristWorld[0];Run();
        const auto completed=itemCompletions;replaceSceneOnPickup=!remove;deleteOnPickup=remove;
        Request(Kind::Pickup,0,1,missionCommand++);Run();
        Require(itemCompletions==completed,"mission callback scene change or deletion cannot complete against stale native objects");
        replaceSceneOnPickup=deleteOnPickup=false;Pointer(engine,0x90,baseGeom);deleted[0]=false;Run();
    }
    RemoveInventory(1);deleted[0]=false;Put(objects[0],0x58,0u);Put(objects[0],0x4C,1);poses[0]=geometry.wristWorld[0];Run();
    const auto beforeConsume=itemCompletions;consumeOnCompletion=true;
    Request(Kind::Pickup,0,1,missionCommand++);Run();consumeOnCompletion=false;
    Require(accepted&&deleted[0]&&itemCompletions==beforeConsume+1,"native ItemWatch may consume the exact item during completion without a later stale dereference");
    Run();
    // The same template can carry a different authored custom-part list.
    Slip(0,player);Slip(1,player);invCount=0;SyncInventory();requested={};
    Id(0x340110,0x110);Id(0x340120,0x110);Id(0x340130,0x110);
    Pointer(image+0x3A0000,0x298,image+0x10EDD0);
    Put(templates[0],0x160,6);Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    for(unsigned n=0;n<3;++n){deleted[n]=false;Put(objects[n],0x50,11u);Put(objects[n],0x90,31u);Put(objects[n],0x94,int(n+3));
        Put(objects[n],0x4C,2);Put(objects[n],0xA1,std::uint8_t(0));Put(objects[n],0xA2,std::uint8_t(0));Put(objects[n],0xA3,std::uint8_t(0));Put(objects[n],0x15C,0u);}
    Put(objects[1],0x15C,1u);Put(objects[1],0x160,99u);
    Add(inventory,nullptr,1);Add(inventory,nullptr,2);Put(objects[1],0x4C,1);Attach(1,player,2);Run();
    const auto variantDeletes=convertedDeletes;const auto variantReserve=pistolReserve;
    Require(QueueInventoryToggle(menuPlayer,2,1),"queue customized instance storage");Run();
    Require(!deleted[0]&&!deleted[1]&&convertedDeletes==variantDeletes&&pistolReserve==variantReserve,
        "same-template custom upgrades are retained independently when their weapon parts differ");
    // Cleanup may retire old hidden copies, but never a selected future draw.
    Put(templates[0],0x160,0xA);Put(objects[1],0x15C,0u);Add(inventory,nullptr,3);
    Put(objects[1],0x4C,1);Attach(1,player,2);Run();
    const std::uint32_t selectedNext[2]{3,0};
    DamageFrom(2);
    Require(QueueInventoryHands(menuPlayer,selectedNext,3),"queue exact draw while replacing duplicate family");Run();
    Require(!deleted[0]&&!deleted[1]&&!deleted[2]&&last.hand[0].ref==3&&!last.hand[1].ref&&
        convertedDeletes==variantDeletes&&pistolReserve==variantReserve+4,
        "duplicate normalization protects the next selected REF even before it is attached");
    RequireRetiredDamageWeapon(2);
    Slip(0,player);Slip(1,player);invCount=0;SyncInventory();requested={};
    ConfigureInventoryAnimations(true);
    inventoryActions.clear();
    for(unsigned n=0;n<2;++n){
        Put(templates[n],0x160,29+int(n));Put(templates[n],0x4C,2);Put(templates[n],0x50,1);
    }
    Put(templates[2],0x160,0xA);Put(templates[2],0x4C,1);Put(templates[2],0x50,0);
    for(unsigned n=3;n<5;++n){
        freshAlive[n-3]=true;deleted[n]=false;
        Object(objects[n],0x3A2000,0x340130,0x110);
    }
    for(auto& item:objects){
        const auto table=Get<unsigned char*>(item,0);
        Pointer(table,0x25C,image+0x114C70);Pointer(table,0x2F0,image+0x10FA00);Pointer(table,0x2EC,image+0x10FAE0);
        Put(item,0x90,31u);Put(item,0xA1,std::uint8_t(0));Put(item,0xA2,std::uint8_t(0));Put(item,0xA3,std::uint8_t(0));
    }
    std::uint64_t shoulderCommand=100000;
    const auto hold=[&](unsigned hand,unsigned ref,unsigned templ,int rounds){
        Put(objects[ref-1],0x50,templ);Put(objects[ref-1],0x94,rounds);Put(objects[ref-1],0x4C,1);
        Add(inventory,nullptr,ref);Attach(hand,player,ref);Run();
    };
    const auto shoulder=[&](unsigned hand,unsigned ref,int side,bool expected=true){
        Request(Kind::Stow,hand,ref,shoulderCommand++);requested.animateStow=true;requested.holsterSlot=side;Run();
        if(accepted!=expected)std::fprintf(stderr,"Shoulder stow: ref=%u hand=%u side=%d expected=%d\n",ref,hand,side,int(expected));
        Require(accepted==expected,"shoulder stow outcome");
        if(InventoryAnimationPending(menuPlayer))CompleteInventoryActions();
        Run();
    };
    const auto shoulderReserve=pistolReserve;
    const auto shoulderDrops=drops;
#if defined(INTERACTION_DROP_GUARD_TEST)
    SetupNativeSight();
    Require(MH_Initialize()==MH_OK,"initialize firearm sight hooks");
    image[sightCaller]=0x90;
    Require(!InstallCarriedWeaponSightForTests(),"a mismatched native sight caller must fail closed");
    image[sightCaller]=0xF6;
    image[allowedCaller+5]=0x90;
    Require(!InstallCarriedWeaponSightForTests(),"a mismatched outfit flag path must fail closed");
    image[allowedCaller+5]=0x84;
    Require(InstallCarriedWeaponSightForTests(),"verified firearm sight and stock outfit checks both install");
#endif
    hold(0,1,11,3);shoulder(0,1,0);
    Require(last.holstered[0].ref==1&&!last.hand[0].ref&&inventoryActions.empty(),"long gun stores on the left without a native drop animation");
#if defined(INTERACTION_DROP_GUARD_TEST)
    ObserveWeapon(3.f,false);Require(!sightChecks&&!sightReports,"weapon recognition still requires native sight of the player");
    ObserveWeapon(9.f,true);Require(sightChecks==2&&!sightReports,"native distance rejection still applies to the shoulder rifle");
    ObserveWeapon(3.f,true);Require(sightReports==1&&observedWeapon==objects[0],"native sight receives the exact rifle stowed over a shoulder");
    Require(Get<unsigned>(player,0xB7C)&0x2000000u,"stowed rifle contributes the native outfit restriction flag");
    allowedRifleTemplate=11;
    ObserveWeapon(3.f,true);Require(!sightReports&&!(Get<unsigned>(player,0xB7C)&0x2000000u),"stock outfit can carry an authorized rifle");
    allowedRifleTemplate=0;
    Require(!reinterpret_cast<void*(__thiscall*)(void*)>(image+rightFirearm)(player),"unrelated reads still see the actual empty right hand");
#endif
    hold(1,2,11,7);shoulder(1,2,1);
    Require(last.holstered[0].ref==1&&last.holstered[1].ref==2&&drops==shoulderDrops&&pistolReserve==shoulderReserve&&
        Get<int>(objects[0],0x94)==3&&Get<int>(objects[1],0x94)==7,"matching rifles keep independent shoulders and magazines");
    for(int h=0;h<2;++h){
        Request(Kind::Pickup,h,unsigned(h+1),shoulderCommand++);Run();
        Require(accepted,"draw exact rifle from either shoulder");Run();
    }
    Require(Get<unsigned>(player,0x328)==1&&Get<unsigned>(player,0x3A8)==2,"two matching rifles can both be held");
    shoulder(0,1,0);shoulder(1,2,1);
    QuickInventory shoulderInventory;
    Require(ReadQuickInventory(menuPlayer,shoulderInventory),"both rifles appear in the wrist inventory");
    for(unsigned ref:{1u,2u}){
        const auto found=std::find_if(shoulderInventory.entries.begin(),shoulderInventory.entries.end(),[&](const auto& row){return row.item.ref==ref;});
        Require(found!=shoulderInventory.entries.end()&&found->loaded==(ref==1?3:7)&&found->reserve==shoulderReserve,
            "wheel reads each rifle's loaded and shared reserve counts");
    }
    hold(0,4,11,4);hold(1,5,11,6);
    Require(last.hand[0].ref==4&&last.hand[1].ref==5,"two extra exact weapons may be held temporarily");
    DamageFrom(4);
    shoulder(0,4,0);
    Require(last.holstered[0].ref==1&&last.holstered[1].ref==2&&last.hand[1].ref==5&&
        drops==shoulderDrops&&pistolReserve==shoulderReserve+4,"third stowed rifle credits ammunition immediately without displacing either shoulder");
    RequireRetiredDamageWeapon(4);
    Require(ReadQuickInventory(menuPlayer,shoulderInventory),"the wheel can read the currently held extra rifle");
    const auto heldExtra=std::find_if(shoulderInventory.entries.begin(),shoulderInventory.entries.end(),[](const auto& row){return row.item.ref==5;});
    Require(heldExtra!=shoulderInventory.entries.end()&&heldExtra->loaded==6&&heldExtra->reserve==shoulderReserve+4,
        "the retained hand reads the new shared reserve without drawing its weapon again");
    DamageFrom(5);
    Require(QueueQuickInventory(menuPlayer,shoulderInventory,emptyHands,2,2),"return fourth weapon through the wheel");
    Run();
    Require(!last.hand[1].ref&&last.holstered[0].ref==1&&last.holstered[1].ref==2&&pistolReserve==shoulderReserve+10,
        "wheel return uses the same two-copy limit and credits the reserve once");
    RequireRetiredDamageWeapon(5);
    hold(1,4,13,4);
#if defined(INTERACTION_DROP_GUARD_TEST)
    ObserveWeapon(1.f,true);Require(sightChecks==1&&sightReports==1&&observedWeapon==objects[3],"only the real held weapon reports when it is already visible");
    ObserveWeapon(3.f,true);Require(sightChecks==2&&sightReports==1&&observedWeapon==objects[0],"carried rifle can be seen beyond the pistol's native distance");
#endif
    hold(0,3,12,5);
    cannotDrop=true;shoulder(0,3,0,false);cannotDrop=false;
    Require(last.hand[0].ref==3&&last.hand[1].ref==4&&last.holstered[0].ref==1&&last.holstered[1].ref==2,
        "failed shoulder replacement preserves both hands and both shoulders");
    shoulder(0,3,0);
    Require(last.holstered[0].ref==3&&last.holstered[1].ref==2&&last.hand[1].ref==4&&drops==shoulderDrops+1&&
        !Get<unsigned>(objects[0],0x58)&&poses[0].position[0]<geometry.headWorld.position[0]&&Get<int>(objects[0],0x94)==3,
        "a different rifle replaces only the chosen shoulder and drops its old rifle with its magazine");
    // A different mission template can describe the same gun and ammunition.
    std::memcpy(templates[3],templates[0],sizeof(templates[3]));
    hold(0,1,14,3);DamageFrom(1);
    shoulder(0,1,1);
    Require(last.holstered[0].ref==3&&last.holstered[1].ref==2&&!last.hand[0].ref&&last.hand[1].ref==4&&
        drops==shoulderDrops+1&&pistolReserve==shoulderReserve+13&&Get<int>(objects[1],0x94)==7,
        "a matching long gun sent to the occupied shoulder adds reserve without dropping the stored one");
    RequireRetiredDamageWeapon(1);
    Run();Require(pistolReserve==shoulderReserve+13,"same-shoulder credit happens once");
    shoulder(1,4,0);
    Require(last.holstered[0].ref==4&&last.holstered[1].ref==2&&Get<int>(objects[2],0x4C)==2,
        "stowing a sidearm leaves the rifle at the same shoulder and accessible in the wheel");
#if defined(INTERACTION_DROP_GUARD_TEST)
    ObserveWeapon(3.f,true);Require(sightReports==1&&(observedWeapon==objects[1]||observedWeapon==objects[2]),"native sight considers either stored rifle");
    Put(objects[1],0x58,3u);
    ObserveWeapon(3.f,true);Require(sightReports==1&&observedWeapon==objects[2],"a receipt owned by a container is excluded and the other rifle is still visible");
    Put(objects[1],0x58,7u);
#endif
    const std::uint32_t drawShouldered[2]{3,0};
    Require(ReadQuickInventory(menuPlayer,shoulderInventory)&&QueueQuickInventory(menuPlayer,shoulderInventory,drawShouldered,1),
        "rifle under a sidearm remains selectable in the wrist inventory");
    Run();Require(last.hand[0].ref==3&&Get<int>(objects[2],0x94)==5,"wrist inventory draws the exact shoulder rifle");
    for(int h=0;h<2;++h){
        const auto ref=h?2u:3u;
        if(h){Request(Kind::Pickup,h,ref,shoulderCommand++);Run();Require(accepted,"draw opposite rifle for test cleanup");Run();}
        Request(Kind::Drop,h,ref,shoulderCommand++);Run();Require(accepted,"dropping the rifle remains a physical release");Run();
    }
#if defined(INTERACTION_DROP_GUARD_TEST)
    ObserveWeapon(1.f,true);Require(sightChecks==1&&!sightReports,"a dropped rifle and a stored pistol are invisible to weapon sight");
    Require(MH_DisableHook(MH_ALL_HOOKS)==MH_OK&&MH_Uninitialize()==MH_OK,"firearm sight hooks detach cleanly");
#endif
    Put(templates[0],0x160,2);Put(templates[0],0x4C,1);Put(templates[0],0x50,0);
    const auto silverballerReserve=pistolReserve;
    hold(0,1,11,3);shoulder(0,1,0);
    hold(1,2,11,7);shoulder(1,2,1);
    Require(last.holstered[0].ref==1&&last.holstered[1].ref==2&&pistolReserve==silverballerReserve&&
        Get<int>(objects[0],0x94)==3&&Get<int>(objects[1],0x94)==7,
        "two identical Silverballers keep independent shoulders and ammunition");
    requested={};
    geometry.resumeGripTracking=true;geometry.knownGrips=3;
    Put(templates[2],0x160,96);
    const auto oldRoot=Get<void*>(engine,0x90);
    Pointer(engine,0x90,oldRoot==baseGeom?sceneRoot:baseGeom);
    hold(1,3,13,0);
    Require(!last.hand[1].ref&&last.holstered[0].ref==3,"the starting rifle case goes to the left shoulder from the native right hand");
    Put(templates[3],0x160,92);
    geometry.actionBusy=true;hold(0,4,14,0);
    geometry.actionBusy=false;Run();
    Require(last.holstered[0].ref==4&&last.holstered[1].ref==3&&!last.hand[0].ref,
        "a case recovered after an action moves the displaced case to the free shoulder");
    Put(templates[1],0x160,30);
    const auto resumeDrops=drops;
    geometry.actionBusy=true;hold(0,5,12,6);
    geometry.actionBusy=false;Run();
    Require(last.holstered[0].ref==5&&last.holstered[1].ref==3&&!last.hand[0].ref&&drops==resumeDrops+1,
        "when the other shoulder is occupied only the replaced case drops");
    unsigned char caseRefs[0x20]{},caseBlock[0x20]{};
    Pointer(caseRefs,4,caseBlock);Pointer(caseRefs,8,caseBlock);
    Put(caseRefs,0xC,16u);Put(caseRefs,0x10,16u);Put(caseRefs,0x14,1u);Put(caseRefs,0x18,1u);
    Put(caseBlock,8,1u);Put(caseBlock,0x10,2u);
    Pointer(objects[2],0x8C,caseRefs);Pointer(objects[2],4,caseLocator);Pointer(caseLocator,0x60,objects[2]);
    Pointer(Get<unsigned char*>(objects[2],0),0x2C8,image+0x24B970);
    Pointer(Get<unsigned char*>(objects[2],0),0x26C,image+0x111760);
    Pointer(Get<unsigned char*>(player,0),0x24C,image+0x116510);
    Pointer(Get<unsigned char*>(player,0),0x250,image+0x116520);
    Jump(0x111760,reinterpret_cast<void*>(&CaseGrip));
    Jump(0x116510,reinterpret_cast<void*>(&AttachCaseModel));
    Jump(0x116520,reinterpret_cast<void*>(&DetachCaseModel));
    Put(modifier,0x14,0u);
    RemoveInventory(2);Put(objects[1],0x58,3u);Put(objects[1],0x4C,2);
    Pointer(objects[1],4,packedLocator);Pointer(packedLocator,0x60,objects[1]);
    Put(caseLocator,0x3C,0x2800u);Put(packedLocator,0x3C,0x2000u);
    const std::uint32_t drawRightCase[2]{0,3};
    Require(ReadQuickInventory(menuPlayer,shoulderInventory)&&QueueQuickInventory(menuPlayer,shoulderInventory,drawRightCase,2),
        "draw the exact packed case into the right hand through the wheel");
    Run();
    Require(last.hand[1].ref==3&&Get<unsigned>(modifier,0x1C)==31&&
        Get<unsigned>(caseLocator,0x3C)==0&&Get<unsigned>(packedLocator,0x3C)==0x2800,
        "the right hand draws the case shell and hides a packed rifle already in the stowed state");
    const std::uint32_t moveLeftCase[2]{3,0};
    Put(caseLocator,0x3C,0x800u);
    Require(ReadQuickInventory(menuPlayer,shoulderInventory)&&QueueQuickInventory(menuPlayer,shoulderInventory,moveLeftCase,3),
        "move the exact packed case to the left hand");
    Run();
    Require(last.hand[0].ref==3&&!last.hand[1].ref&&Get<unsigned>(modifier,0x1C)==32&&
        Get<unsigned>(caseLocator,0x3C)==0&&Get<unsigned>(packedLocator,0x3C)==0x2800,
        "moving the case preserves its shell and packed rifle visibility");
    Pointer(objects[2],0x8C,nullptr);
    hold(1,2,12,5);
    Require(last.hand[1].ref==2&&Get<unsigned>(packedLocator,0x3C)==0x2000,
        "unpacking restores the hidden bit added for the rifle and preserves native flags");
    Slip(0,player);Slip(1,player);requested={};
    Put(modifier,0x14,0u);
    Put(templates[0],0x160,0x27);
    hold(0,1,11,0);
    const auto replaceDrops=drops;
    shoulder(0,1,0);
    Require(last.holstered[0].ref==1&&last.hand[0].ref==0&&drops==replaceDrops+1,
        "a fire extinguisher replaces the rifle in the same large shoulder slot");
    QuickInventory toolWheel{};
    const std::uint32_t drawTool[2]{1,0};
    Require(ReadQuickInventory(menuPlayer,toolWheel)&&QueueQuickInventory(menuPlayer,toolWheel,drawTool,1),
        "the holstered extinguisher is available from the wheel");
    Run();Require(last.hand[0].ref==1,"the wheel returns the same large tool instance");
    std::printf("PASS native interaction fixture: independent inventory Silverballers, exact offhand retention, tool release/transfer, current-pose drops; velocity samples=%u\n",velocities);
    return 0;
}
