#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "reload_game.hpp"
#include "../../src/gameplay_camera_fixture.hpp"
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {
// Link this test at 0x400000 without ASLR. The original entry prefixes have
// absolute 0x820820/0x82083C and 0x752974 operands, owned by this test's BSS.
volatile unsigned char fixturePadding[0x800000];
unsigned char* image{};
unsigned char player[0x1600]{}, otherPlayer[0x1600]{}, data[0x6980]{};
GameplayCameraFixture cameraControl;
unsigned char sys[0xC0]{}, engine[0xC0]{}, menu[8]{}, gui[0x320]{};
unsigned char weapon[0x160]{}, otherWeapon[0x160]{}, itemTemplate[0x200]{}, ground[0x300]{};
unsigned char actorModel[0x300]{}, baseGeom[0x70]{}, modifier[0x310]{};
unsigned char actorBase[0x70]{};
unsigned char weaponModel[0x300]{}, modelModifier[0x310]{}, lookup[64]{};
unsigned char weaponBones[0x600]{}, actorBones[0x600]{}, primitiveControl[0x20]{};
unsigned char actionManager[8]{}, action[8]{};
unsigned char ammoInventory[0x80]{}, ammoTemplate[0x80]{}, returnedAmmo[0x100]{}, ammoStack[0x100]{};
int roundsToReturn=0;
bool ammoAlive=false, rejectAmmo=false;
unsigned refundCalls=0, refundDiscards=0;
int reserveCount=32;
unsigned nativeFrames{},nativeReloads{},nativeChambers{},hideCalls{},commitCalls{},setCalls{};
unsigned nativeBoneCalls{};
unsigned handsTickCalls{};
unsigned dualReloadHand=2;
std::uint32_t dualReloadRef{};
bool dualReloadAccepted=false;
void* reloadedWeapon=nullptr;
DWORD nativeThread{};
bool hidden{},failReserve{};
uintptr_t refWeapon{};
InteractionBridge::State buttonState{};
BOOL __cdecl ButtonState(InteractionBridge::State* out){*out=buttonState;return TRUE;}

void Require(bool condition,const char* message) {
    if (!condition) { std::fprintf(stderr,"FAIL: %s\n",message); ExitProcess(1); }
}
void __cdecl HandsTick(std::uintptr_t actor) {
    Require(actor==reinterpret_cast<std::uintptr_t>(player)&&GetCurrentThreadId()==nativeThread,"shared hands callback identity/thread");
    Require(nativeFrames>handsTickCalls,"hands callback follows original native update");
    ++handsTickCalls;
    if(dualReloadHand<2)dualReloadAccepted=ReloadGame::RequestDualReload(actor,dualReloadRef,dualReloadHand);
}
template<class T> void Put(unsigned char* memory,std::size_t offset,T value) { std::memcpy(memory+offset,&value,sizeof(value)); }
void Pointer(unsigned char* memory,std::size_t offset,void* value) { Put(memory,offset,reinterpret_cast<uintptr_t>(value)); }
void Jump(uintptr_t rva,void* fn) {
    unsigned char code[]{0xE9,0,0,0,0};
    const std::uint32_t rel=static_cast<std::uint32_t>(reinterpret_cast<uintptr_t>(fn)-reinterpret_cast<uintptr_t>(image+rva)-5);
    std::memcpy(code+1,&rel,4); std::memcpy(image+rva,code,5);
}
void __fastcall NativeFrame(void* current,void*) {
    ++nativeFrames; nativeThread=GetCurrentThreadId();
    Require(current==player || current==otherPlayer,"frame trampoline lost ECX");
}
void __fastcall NativeReload(void* current,void*,void* gun) {
    ++nativeReloads;
    reloadedWeapon=gun;
    Require((current==player || current==otherPlayer) && (gun==weapon || gun==otherWeapon),"Reload trampoline lost thiscall argument");
}
void __fastcall NativeChamber(void* current,void*,void* gun) {
    ++nativeChambers;
    Require((current==player || current==otherPlayer) && (gun==weapon || gun==otherWeapon),"Chamber trampoline lost thiscall argument");
}
void* __fastcall RightItem(void*,void*) { return weapon; }
void* __cdecl Ref(std::uint32_t reference) {
    if (reference==1) return reinterpret_cast<void*>(refWeapon);
    if (reference==2) return itemTemplate;
    if (reference==3) return otherWeapon;
    if (reference==40) return ammoTemplate;
    if (reference==41&&ammoAlive) return returnedAmmo;
    return nullptr;
}
void* __fastcall FindInventory(void* actor,void*,const char* name){
    Require(actor==player&&!std::strcmp(name,"Inventory"),"refund uses the verified inventory");return ammoInventory;
}
void* __fastcall MakeAmmo(void* templ,void*,void* root,unsigned tag,bool first,bool second){
    Require(templ==ammoTemplate&&root==baseGeom&&tag==0x4954454d&&!first&&!second&&!ammoAlive,"refund creates the original ammunition type");
    ammoAlive=true;return returnedAmmo;
}
std::uint32_t __fastcall AmmoRef(void* ammo,void*){Require(ammo==returnedAmmo&&ammoAlive,"return ammo reference");return 41;}
void __fastcall AmmoCount(void* ammo,void*,int rounds){Require(ammo==returnedAmmo&&rounds==roundsToReturn,"exact returned round count");Put(returnedAmmo,0x84,rounds);}
bool __fastcall HideAmmo(void* ammo,void*,int state,void* unused){
    Require(ammo==returnedAmmo&&state==2&&!unused,"returned ammunition never becomes a world pickup");return true;
}
void __fastcall RemoveAmmo(void* ammo,void*){Require(ammo==returnedAmmo&&ammoAlive,"clean up refused ammo");ammoAlive=false;++refundDiscards;}
void* __fastcall AddAmmo(void* target,void*,std::uint32_t ref){
    ++refundCalls;
    Require(target==ammoInventory&&ref==41&&ammoAlive&&GetCurrentThreadId()==nativeThread,"credit goes through native AddItem on the player thread");
    if(rejectAmmo)return nullptr;
    int rounds=0;std::memcpy(&rounds,returnedAmmo+0x84,sizeof(rounds));
    reserveCount+=rounds;ammoAlive=false;return ammoStack;
}
void Recycle(std::uintptr_t hero){
    if(roundsToReturn&&ReloadGame::ReturnCartridges(hero,40,roundsToReturn))roundsToReturn=0;
}
int __fastcall Capacity(void* gun,void*) { Require(gun==weapon || gun==otherWeapon,"capacity ECX"); return 7; }
int __fastcall Reserve(void* actor,void*,void* gun) {
    Require(actor==player && (gun==weapon || gun==otherWeapon),"reserve ABI"); return reserveCount;
}
void __fastcall SetReserve(void* actor,void*,void* gun,int count) {
    ++setCalls;
    Require(GetCurrentThreadId()==nativeThread && actor==player && (gun==weapon || gun==otherWeapon),"reserve changed outside native thread");
    if (!failReserve) reserveCount=count;
}
void __fastcall SetCount(void* gun,void*,int count) {
    ++setCalls; Require(GetCurrentThreadId()==nativeThread,"count changed outside native thread");
    Put(static_cast<unsigned char*>(gun),0x94,count);
}
void __fastcall SetChamber(void* gun,void*,bool chamber) {
    ++setCalls; Require(GetCurrentThreadId()==nativeThread,"chamber changed outside native thread");
    int count{}; std::memcpy(&count,static_cast<unsigned char*>(gun)+0x94,4);
    Put(static_cast<unsigned char*>(gun),0x98,static_cast<unsigned char>(chamber && count>0));
}
constexpr float identity[]{0,0,1, 0,1,0, 1,0,0};
void Pose(float* basis,float* position,float x,float y,float z) {
    std::memcpy(basis,identity,sizeof(identity)); position[0]=x;position[1]=y;position[2]=z;
}
void __fastcall ItemRoot(void*,void*,float* basis,float* position) { Pose(basis,position,100,200,300); }
void __fastcall Local(void*,void*,float* basis,float* position) { Pose(basis,position,10,20,30); }
void __fastcall Root(void*,void*,float* basis,float* position) { Pose(basis,position,400,500,600); }
bool __fastcall Bone(void* mod,void*,float* basis,float* position,unsigned index,void* model,void* overrideBones) {
    ++nativeBoneCalls;
    Require(mod==modifier && model==ground && overrideBones==nullptr,
            "GetIKBoneMatPos thiscall / five stack arguments incorrect");
    Pose(basis,position,static_cast<float>(index),static_cast<float>(index*2),static_cast<float>(index*3)); return true;
}
void __fastcall Hide(void* model,void*,unsigned index,bool value) {
    Require(GetCurrentThreadId()==nativeThread && model==ground && index==1,"HideBone ABI/thread/filter");
    ++hideCalls; hidden=value;
}
void __fastcall ExistingChamber(void*,void*,void*) {}
struct Configuration {
    unsigned calls{};
    bool manage=true,magPresent=true,requestNative=false,nativeAccepted=false;
    ReloadGame::Context last{};
    ReloadLogic::AmmoCommand command{};
    bool accepted{};
    std::uint64_t acknowledged{};
} configuration;
bool knownPickup=false;
bool KnownMagazine(std::uintptr_t hero,std::uintptr_t item,std::uint32_t ref){
    return knownPickup&&hero==reinterpret_cast<std::uintptr_t>(player)&&item==reinterpret_cast<std::uintptr_t>(weapon)&&ref==1;
}
bool Frame(const ReloadGame::Context& context,ReloadLogic::AmmoCommand& output,void* user) {
    auto& state=*static_cast<Configuration*>(user);
    Require(GetCurrentThreadId()==nativeThread && context.gameThread==nativeThread,"callback not on original native thread");
    ++state.calls; state.last=context; output=state.command;
    if(context.dualMagazineEject){
        const int chamber=context.chamber?1:0;
        output={true,1,context.generation,context.weaponId,context.count,context.reserve,context.chamber,
            chamber,context.reserve+context.count-chamber,context.chamber};
        Require(ReloadGame::SetMagazinePresent(false),"dual ejection can hide the selected magazine");
        return true;
    }
    if(state.requestNative)state.nativeAccepted=ReloadGame::RequestNativeReload(context);
    if (context.supported) Require(ReloadGame::SetMagazinePresent(state.magPresent),"game-thread clip request rejected");
    return state.manage;
}
void Complete(std::uint64_t id,bool accepted,void* user) {
    auto& state=*static_cast<Configuration*>(user);
    Require(GetCurrentThreadId()==nativeThread,"commit callback left native thread");
    state.accepted=accepted; state.acknowledged=id; ++commitCalls;
}
void Request(std::uint64_t id,int count,int reserve,bool chamber) {
    const auto& old=configuration.last;
    configuration.command={true,id,old.generation,old.weaponId,old.count,old.reserve,old.chamber,count,reserve,chamber};
}
using Tick=void (__thiscall*)(void*);
using Action=void (__thiscall*)(void*,void*);
void Run() { reinterpret_cast<Tick>(image+0x1ED820)(player); }
DWORD WINAPI AnotherThread(void*) {
    const auto before=configuration.calls;
    reinterpret_cast<Tick>(image+0x1ED820)(player);
    Require(configuration.calls==before,"second native thread entered game adapter"); return 0;
}

// Exact verified prefixes. Only the three hooked original functions execute
// these prefixes; the other synthetic native helpers are changed to ABI
// recorder jumps AFTER installation validates their original signatures.
struct Prefix { uintptr_t rva; const char* hex; };
constexpr Prefix prefixes[]{
    {0x1ED820,"d981ac0f0000d81d74297500dfe0"},
    {0x1FBBB0,"a13c08820053568bf18b88480a000085c957"},
    {0x11CF60,"53568bf18b0657ff90c40400008b7c2410"},
    {0xE5BE0,"a1c0a08b0085c07501"},
    {0x2D1350,"8b442404898194000000c20400"},
    {0x10FAE0,"568bf18b06ff90f002000085c07413"},
    {0x10FA20,"568bf18b465085c074248b06ff90e4020000"},
    {0x1FD990,"a120088200538bd98b88b8000000"},
    {0x1FDAA0,"538b5c240c85db578bf97d0233db568b742410"},
    {0x111210,"8b01ffa054020000"},
    {0xE5E40,"8b4904e9e8b5f4ff"},
    {0xE6990,"8b4904e9a8cbf4ff"},
    {0x6F0F0,"b800300000e826952b00538bd90fb74310"},
    {0x24D8D0,"8b8160010000c3"},
    {0x115DE0,"8b5424088b41048b898400000052"}
};
unsigned Hex(char ch) { return ch>='0' && ch<='9' ? ch-'0' : ch-'a'+10; }
void Stub(const Prefix& prefix) {
    const auto length=std::strlen(prefix.hex)/2;
    for (std::size_t i=0;i<length;++i) image[prefix.rva+i]=static_cast<unsigned char>((Hex(prefix.hex[i*2])<<4)|Hex(prefix.hex[i*2+1]));
    image[prefix.rva+length]=0xC3;
}
void NativeTail(uintptr_t rva,std::size_t prefixLength,void* recorder,bool frame,bool chamber) {
    unsigned char code[32]{}; std::size_t n{};
    if (!frame) {
        if (!chamber) { const unsigned char mov[]{0x8B,0x7C,0x24,0x10}; std::memcpy(code+n,mov,4); n+=4; }
        code[n++]=0x57; // weapon stack arg
        code[n++]=0x8B;code[n++]=0xCE; // ECX=this saved in ESI
    }
    code[n++]=0xB8; const auto pointer=reinterpret_cast<uintptr_t>(recorder); std::memcpy(code+n,&pointer,4);n+=4;
    code[n++]=0xFF;code[n++]=0xD0;
    if (!frame) { code[n++]=0x5F;code[n++]=0x5E;code[n++]=0x5B;code[n++]=0xC2;code[n++]=4;code[n++]=0; }
    else code[n++]=0xC3;
    std::memcpy(image+rva+prefixLength,code,n);
}
void SetupObject(unsigned char* object,uintptr_t table) { Pointer(object,0,image+table); Pointer(object,4,baseGeom); }
} // namespace

int main() {
    const auto paddingBegin=reinterpret_cast<uintptr_t>(&fixturePadding[0]);
    Require(0x752974>=paddingBegin && 0x821000<=paddingBegin+sizeof(fixturePadding),
            "link fixture at 0x400000 with --disable-dynamicbase");
    image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x59C000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    Require(image,"synthetic executable allocation");
    const auto executable=reinterpret_cast<uintptr_t>(image);
    Require(MH_Initialize()==MH_OK,"MinHook initialization");
    Require(!ReloadGame::Install(executable,Frame,Complete,&configuration),"bad signatures accepted");
    for (const auto& prefix:prefixes) Stub(prefix);
    NativeTail(0x1ED820,14,reinterpret_cast<void*>(&NativeFrame),true,false);
    NativeTail(0x1FBBB0,18,reinterpret_cast<void*>(&NativeReload),false,false);
    NativeTail(0x11CF60,17,reinterpret_cast<void*>(&NativeChamber),false,true);
    FlushInstructionCache(GetCurrentProcess(),image,0x4BC000);
    Require(MH_CreateHook(image+0x11CF60,reinterpret_cast<void*>(&ExistingChamber),nullptr)==MH_OK,"conflict setup");
    Require(!ReloadGame::Install(executable,Frame,Complete,&configuration),"preexisting hook accepted");
    Require(MH_EnableHook(image+0x1ED820)==MH_ERROR_NOT_CREATED && MH_EnableHook(image+0x1FBBB0)==MH_ERROR_NOT_CREATED,
            "failed install did not roll back its own hooks");
    Require(MH_EnableHook(image+0x11CF60)==MH_OK,"rollback removed another module's hook");
    Require(MH_DisableHook(image+0x11CF60)==MH_OK && MH_RemoveHook(image+0x11CF60)==MH_OK,"conflict cleanup");
    Require(ReloadGame::Install(executable,Frame,Complete,&configuration,KnownMagazine,Recycle),"valid install");
    Require(ReloadGame::Install(executable,Frame,Complete,&configuration,KnownMagazine,Recycle),"same install not idempotent");
    Require(!ReloadGame::Install(executable+1,Frame,Complete,&configuration),"different image reused installed hooks");

    Jump(0xE5BE0,reinterpret_cast<void*>(&Ref)); Jump(0x10FA20,reinterpret_cast<void*>(&Capacity));
    Jump(0x1FD990,reinterpret_cast<void*>(&Reserve)); Jump(0x1FDAA0,reinterpret_cast<void*>(&SetReserve));
    Jump(0x2D1350,reinterpret_cast<void*>(&SetCount)); Jump(0x10FAE0,reinterpret_cast<void*>(&SetChamber));
    Jump(0x111210,reinterpret_cast<void*>(&ItemRoot)); Jump(0xE5E40,reinterpret_cast<void*>(&Local));
    Jump(0xE6990,reinterpret_cast<void*>(&Root)); Jump(0x6F0F0,reinterpret_cast<void*>(&Bone));
    Jump(0x115DE0,reinterpret_cast<void*>(&Hide));
    SetupObject(player,0x390E8C);SetupObject(otherPlayer,0x390E8C);
    SetupObject(weapon,0x3A0000);SetupObject(otherWeapon,0x3A0000);
    SetupObject(itemTemplate,0x3A1000);SetupObject(ground,0x3A2000);
    Pointer(image+0x390E8C,0x4C4,reinterpret_cast<void*>(&RightItem));
    for (auto off:{0x2F0,0x2F4,0x2EC,0x2F8,0x254}) {
        const uintptr_t rva=off==0x2F0?0x10FA00:off==0x2F4?0x2D1350:off==0x2EC?0x10FAE0:off==0x2F8?0x10FA20:0x111220;
        Pointer(image+0x3A0000,off,image+rva);
    }
    Pointer(image+0x3A1000,0x300,image+0x24D8D0);Put(itemTemplate,0x160,2);
    Put(weapon,0x50,std::uint32_t(2));Put(otherWeapon,0x50,std::uint32_t(2));
    Put(weapon,0x94,7);Put(weapon,0x98,std::uint8_t(1));Put(otherWeapon,0x94,7);Put(otherWeapon,0x98,std::uint8_t(1));
    Put(weapon,0xA8,2);Put(otherWeapon,0xA8,2);
    Put(weapon,0xD8,std::uint8_t(1));Put(otherWeapon,0xD8,std::uint8_t(1));
    Pointer(weapon,0x124,ground);Pointer(otherWeapon,0x124,ground);Put(weapon,0x10C,1);Put(otherWeapon,0x10C,1);
    Put(player,0x3AC,std::uint8_t(1));Put(player,0x3A8,std::uint32_t(1));
    Pointer(player,0x84,modelModifier);Pointer(player,0x6C,actorModel);
    Put(player,0x298,100.f); // AimTarget.x is a float, never a Model*.
    Pointer(ground,0x84,modifier);Pointer(ground,0x6C,weaponModel);
    // Animation::Model has no Geom+4 or BoneModifier+84 contract. Poison both
    // to catch a fixture accidentally accepting the former mixed object type.
    Put(actorModel,4,11.f);Put(actorModel,0x84,12.f);Put(weaponModel,4,13.f);Put(weaponModel,0x84,14.f);
    Pointer(weaponModel,0x294,weaponBones);Pointer(actorModel,0x294,actorBones);
    Put(weaponModel,0x1FC,32);Put(actorModel,0x1FC,32);Put(modifier,0x10,std::uint16_t(32));Put(modelModifier,0x10,std::uint16_t(32));
    for (unsigned index=0;index<32;++index) {
        float basis[9]{},position[3]{};
        Pose(basis,position,static_cast<float>(index),static_cast<float>(index*2),static_cast<float>(index*3));
        std::memcpy(actorBones+index*0x30,basis,sizeof(basis));
        std::memcpy(actorBones+index*0x30+0x24,position,sizeof(position));
    }
    float actorGroundBasis[9]{},actorGroundPosition[3]{};
    Pose(actorGroundBasis,actorGroundPosition,400,500,600);
    Pointer(player,4,actorBase);
    std::memcpy(actorBase,actorGroundBasis,sizeof(actorGroundBasis));
    std::memcpy(actorBase+0x24,actorGroundPosition,sizeof(actorGroundPosition));
    // Native frame callback sees bone zero at the local origin; the actor
    // geometry is hundreds of units away. Do not map hands around world zero.
    float localPosition[3]{};std::memcpy(actorBones+0x24,localPosition,sizeof(localPosition));
    Put(baseGeom,0x68,uintptr_t(1));Pointer(actorModel,0xC,lookup);
    lookup[5]=5;lookup[17]=17;lookup[23]=23;
    Pointer(data,0xA40,player);Pointer(data,0xA1C,menu);Pointer(menu,4,gui);Pointer(sys,0xB8,engine);
    cameraControl.Init(image,data,player);
    Pointer(image,0x42083C,data);Pointer(image,0x420820,sys);Pointer(image,0x4BA0C0,data);
    Pointer(image,0x4ACA30,primitiveControl);Pointer(primitiveControl,0x18,data);
    Pointer(reinterpret_cast<unsigned char*>(0x820000),0x83C,data);
    Pointer(reinterpret_cast<unsigned char*>(0x820000),0x820,sys);
    Put(reinterpret_cast<unsigned char*>(0x752974),0,0.f);
    refWeapon=reinterpret_cast<uintptr_t>(weapon);
    FlushInstructionCache(GetCurrentProcess(),image,0x4BC000);

    const auto reload=reinterpret_cast<Action>(image+0x1FBBB0);
    const auto chamber=reinterpret_cast<Action>(image+0x11CF60);
    Require(!ReloadGame::RegisterHandsTick(PlayerTick::Version+1,HandsTick)&&
        !ReloadGame::RegisterHandsTick(PlayerTick::Version,nullptr),"incompatible or empty hands callback accepted");
    Require(ReloadGame::RegisterHandsTick(PlayerTick::Version,HandsTick)&&
        ReloadGame::RegisterHandsTick(PlayerTick::Version,HandsTick),"shared update bridge registration/idempotence");
    Require(!ReloadGame::RegisterHandsTick(PlayerTick::Version,+[](std::uintptr_t){}),"second owner replaced the hands callback");
    Require(!ReloadGame::SetMagazinePresent(false),"worker changed native visibility");
    Run();Require(configuration.calls==1 && !configuration.last.gameplay && !ReloadGame::Snapshot().managed &&
        configuration.last.availability==ReloadGame::Availability::Disabled,"disabled adapter claimed weapon / wrong reason");
    Require(handsTickCalls==1,"hands update stopped when physical reload disabled");
    reinterpret_cast<Tick>(image+0x1ED820)(otherPlayer);
    Require(handsTickCalls==1,"shared hands callback ran for a non-player actor");
    ReloadGame::SetEnabled(true);
    Pointer(player,0x17C,actionManager);Pointer(actionManager,4,action);Put(action,4,13);Run();
    Require(configuration.last.busy && !ReloadGame::Snapshot().managed && configuration.last.availability==ReloadGame::Availability::Busy,
        "unacquired busy weapon claimed halfway through action / wrong reason");
    Pointer(player,0x6C,nullptr);Pointer(player,0x298,actorModel);Run();
    Require(!configuration.last.headWorld.valid && !configuration.last.wristWorld[0].valid &&
        !configuration.last.wristWorld[1].valid,
        "actor AimTarget +298 accepted as a fallback model");
    Pointer(player,0x6C,actorModel);Put(player,0x298,100.f);
    const auto priorNativeBones=nativeBoneCalls;
    Pointer(ground,0x6C,nullptr);Put(ground,0x1FC,32);Pointer(ground,0x294,weaponBones);Run();
    Require(!configuration.last.clipWorld.valid && nativeBoneCalls==priorNativeBones,
        "ground object falsely used as Animation::Model / native bone call escaped missing model");
    Pointer(ground,0x6C,weaponModel);Put(ground,0x1FC,0);Pointer(ground,0x294,nullptr);
    Pointer(player,0x17C,nullptr);Run();
    Require(configuration.last.supported && configuration.last.gameplay && !configuration.last.busy &&
        configuration.last.count==7 && configuration.last.reserve==32 && configuration.last.capacity==7 && configuration.last.chamber,
        "supported single Silverballer snapshot");
    Require(configuration.last.weaponType==2 && configuration.last.availability==ReloadGame::Availability::Ready &&
        std::strcmp(ReloadGame::AvailabilityName(configuration.last.availability),"ready")==0,
        "supported weapon diagnostics wrong");
    Require(configuration.last.weaponWorld.valid && configuration.last.clipWorld.valid && configuration.last.headWorld.valid &&
        configuration.last.wristWorld[0].valid && configuration.last.wristWorld[1].valid,"verified geometry callbacks missing");
    Require(configuration.last.weaponGeometry==reinterpret_cast<std::uintptr_t>(ground),"reload outline must select the rendered ground geometry");
    Require(configuration.last.weaponWorld.position[0]==110 && configuration.last.clipWorld.position[0]==111 &&
        configuration.last.wristWorld[0].position[0]==417 && configuration.last.bodyWorld.basis[2]==-1,
        "Glacier geometry composition/body basis incorrect");
    Require(configuration.last.bodyWorld.position[0]==400&&configuration.last.bodyWorld.position[1]==500&&configuration.last.bodyWorld.position[2]==600,
        "render-local bone zero replaced actor world root during reload");
    reload(player,weapon);chamber(player,weapon);
    Require(nativeReloads==0 && nativeChambers==0 && ReloadGame::Snapshot().blockedReload==1 && ReloadGame::Snapshot().blockedChamber==1,
        "managed autoReload/autoChamber escaped interception");
    reload(otherPlayer,weapon);chamber(otherPlayer,weapon);reload(player,otherWeapon);chamber(player,otherWeapon);
    Require(nativeReloads==2 && nativeChambers==2,"AI or another weapon intercepted / action RET4 incorrect");
    const unsigned callbacks=configuration.calls;
    reinterpret_cast<Tick>(image+0x1ED820)(otherPlayer);Require(configuration.calls==callbacks,"nonplayer frame callback");

    configuration.magPresent=false;Request(1,1,38,true);Run();
    Require(configuration.accepted && configuration.acknowledged==1 && reserveCount==38 && hidden && ReloadGame::Snapshot().committed==1,
        "physical ejection not atomically applied/visualized");
    const auto writes=setCalls;Run();Require(!configuration.accepted && setCalls==writes,"same command applied twice");
    configuration.command={};Run();configuration.magPresent=true;Request(2,8,31,true);Run();
    Require(configuration.accepted && !hidden && reserveCount==31,"tactical capacity+1 insert lost chamber / magazine visibility");
    configuration.command={};Run();Request(3,8,31,true);configuration.command.pairedTransaction=true;
    const auto pairWrites=setCalls;Run();Require(!configuration.accepted&&setCalls==pairWrites,"unverified paired magazine transaction accepted on an ordinary pistol");
    configuration.command={};Run();
    configuration.magPresent=false;Request(3,8,30,true);Run();
    Require(!configuration.accepted && reserveCount==31 && !hidden,"rejected command changed ammo or native clip visibility");
    configuration.magPresent=true;configuration.command={};Run();
    Put(weapon,0x94,7);Run();Require(configuration.last.observedShots==1 && ReloadGame::Snapshot().shots==1,"native shot consumption not observed");
    Request(4,7,31,false);Run();Require(configuration.accepted,"empty-chamber step rejected");
    configuration.command={};Run();chamber(player,weapon);Require(nativeChambers==2,"native automatic racking bypassed physical step");
    Request(5,7,31,true);Run();Require(configuration.accepted,"physical racking commit rejected");

    configuration.command={};Run();Request(6,1,37,true);failReserve=true;Run();
    Require(!configuration.accepted && reserveCount==31,"failed native setter not rejected");
    int count{};std::memcpy(&count,weapon+0x94,4);Require(count==7,"failed native commit not rolled back");failReserve=false;
    configuration.command={};Run();
    const auto generation=configuration.last.generation;
    refWeapon=reinterpret_cast<uintptr_t>(otherWeapon);Run();
    Require(configuration.last.generation>generation && configuration.last.weapon==reinterpret_cast<uintptr_t>(otherWeapon),"same ref/replaced pointer not invalidated");
    Request(7,1,37,true);configuration.command.generation=generation;Run();Require(!configuration.accepted,"old lifecycle command accepted");
    configuration.command={};
    const auto pauseGeneration=configuration.last.generation;
    Put(gui,0x31C,1UL);Run();Require(!configuration.last.gameplay && configuration.last.supported &&
        configuration.last.generation==pauseGeneration && configuration.last.weaponType==2 &&
        configuration.last.availability==ReloadGame::Availability::Menu,"menu pause discarded valid weapon ownership / cached reason");
    reload(player,otherWeapon);Require(nativeReloads==2,"menu pause allowed native autoReload to destroy physical state");Put(gui,0x31C,0UL);Run();
    const auto busyGeneration=configuration.last.generation;
    Pointer(player,0x17C,actionManager);Pointer(actionManager,4,action);Put(action,4,13);Run();
    Require(configuration.last.busy && ReloadGame::Snapshot().managed && configuration.last.generation==busyGeneration,
        "busy action released an existing physical reload claim");
    reload(player,otherWeapon);chamber(player,otherWeapon);
    Require(nativeReloads==2 && nativeChambers==2,"busy action allowed native reload/chamber to bypass the physical state");
    const auto busyWrites=setCalls;
    Request(8,1,37,true);Run();
    Require(!configuration.accepted && configuration.acknowledged==8 && setCalls==busyWrites && ReloadGame::Snapshot().managed,
        "busy claim accepted an ammo commit or released interception");
    configuration.command={};
    Pointer(player,0x17C,nullptr);Run();
    Put(itemTemplate,0x160,3);Run();
    Require(configuration.last.supported && ReloadGame::Snapshot().managed && configuration.last.weaponType==3 &&
        configuration.last.availability==ReloadGame::Availability::Ready,"pickup Silverballer rejected / wrong type");
    Request(9,1,37,true);Run();Require(configuration.accepted,"pickup Silverballer ejection rejected");
    configuration.command={};Run();Request(10,8,30,true);Run();
    Require(configuration.accepted,"pickup Silverballer capacity+1 insertion rejected");
    configuration.command={};Run();Request(11,8,30,false);Run();
    Require(configuration.accepted,"pickup Silverballer empty-chamber step rejected");
    configuration.command={};Run();chamber(player,otherWeapon);
    Require(nativeChambers==2,"pickup Silverballer automatic chamber escaped interception");
    Request(12,8,30,true);Run();Require(configuration.accepted,"pickup Silverballer physical rack rejected");
    configuration.command={};
    Put(itemTemplate,0x160,10);Run();
    Require(configuration.last.supported && ReloadGame::Snapshot().managed && configuration.last.weaponType==10,
        "magazine-fed Browning profile rejected");
    for(int type:{5,6,12,24,30,33}) {Put(itemTemplate,0x160,type);Run();Require(configuration.last.supported,"additional magazine-family native ABI rejected");}
    Put(otherWeapon,0x94,6);Put(otherWeapon,0x98,std::uint8_t(1));
    for(int type:{17,18,19,186}) {Put(itemTemplate,0x160,type);Run();Require(configuration.last.supported,"revolver ABI rejected");}
    const auto cylinderHides=hideCalls;
    Request(13,6,30,false);Run();Require(configuration.accepted,"open cylinder readiness commit rejected");
    configuration.command={};Run();Require(hideCalls==cylinderHides,"cylinder cartridge bone treated as detachable magazine");
    Request(14,7,29,false);Run();Require(configuration.accepted,"individual cylinder cartridge insertion rejected");
    configuration.command={};Run();Request(15,7,29,true);Run();Require(configuration.accepted,"cylinder close rejected");
    configuration.command={};Run();Request(16,8,28,true);Run();Require(!configuration.accepted,"revolver capacity+1 accepted");
    configuration.command={};
    for(int type:{7,22,23,26,4,28,29,31}){
        Put(itemTemplate,0x160,type);Put(otherWeapon,0xA8,1);Run();
        Require(configuration.last.supported&&configuration.last.operation==1,"manual/pump/sniper ABI rejected");
    }
    Put(itemTemplate,0x160,26);Run();
    Request(17,7,29,false);Run();Require(configuration.accepted,"manual empty chamber commit rejected");
    configuration.command={};Run();const auto manualChambers=nativeChambers;chamber(player,otherWeapon);
    Require(nativeChambers==manualChambers,"manual automatic cycle bypassed physical guard");
    Request(18,7,29,true);Run();Require(configuration.accepted,"manual cycle commit rejected");
    configuration.command={};Put(itemTemplate,0x160,15);Run();
    Require(!configuration.last.supported,"prop weapon claimed");
    Put(otherWeapon,0xA8,2);
    Put(itemTemplate,0x160,2);Put(player,0x3AC,std::uint8_t(0));Run();
    Require(!configuration.last.supported && configuration.last.availability==ReloadGame::Availability::NoRightWeapon,
        "holstered pistol diagnostic wrong");
    Put(player,0x3AC,std::uint8_t(1));Put(player,0x32C,std::uint8_t(1));Put(player,0x328,std::uint32_t(1));Run();
    Require(!configuration.last.supported && configuration.last.availability==ReloadGame::Availability::DualWeapons,
        "dual weapons accepted / diagnostic wrong");
    Put(player,0x328,std::uint32_t(4));Run();
    Require(configuration.last.supported&&configuration.last.weaponHand==1&&ReloadGame::Snapshot().managed,
        "an occupied offhand with a non-weapon does not disable the right firearm's reload");
    Put(player,0x328,std::uint32_t(1));
    Put(player,0x3AC,std::uint8_t(0));Run();
    Require(configuration.last.supported&&configuration.last.weaponHand==0&&ReloadGame::Snapshot().managed,
        "single left pistol uses the same guarded reload adapter");
    const auto leftNativeReloads=nativeReloads;reload(player,otherWeapon);
    Require(nativeReloads==leftNativeReloads,"left pistol reload interception uses its actual slot");
    Put(gui,0x31C,1UL);Run();Require(configuration.last.supported&&!configuration.last.gameplay&&configuration.last.weaponHand==0,
        "left pistol ownership survives menus");Put(gui,0x31C,0UL);Put(player,0x3AC,std::uint8_t(1));
    Put(player,0x32C,std::uint8_t(0));Put(player,0x328,std::uint32_t(0));Put(otherWeapon,0xA8,1);Run();
    Require(!configuration.last.supported && configuration.last.weaponType==2 &&
        configuration.last.availability==ReloadGame::Availability::UnsupportedAmmo,"manual weapon operation accepted / diagnostic wrong");
    Put(otherWeapon,0xA8,2);Put(otherWeapon,0x94,9);Run();
    Require(!configuration.last.supported && configuration.last.availability==ReloadGame::Availability::InvalidAmmo,
        "invalid count accepted / diagnostic wrong");
    Put(otherWeapon,0x94,7);Run();
    Put(engine,0xBC,std::uint8_t(1));Run();
    Require(!configuration.last.gameplay && configuration.last.supported && ReloadGame::Snapshot().managed &&
        configuration.last.availability==ReloadGame::Availability::GamePaused,"engine pause lost ownership / diagnostic wrong");
    Put(engine,0xBC,std::uint8_t(0));Run();
    for(int mode:{7,8}) {
        cameraControl.Mode(mode);Run();
        Require(!configuration.last.gameplay&&configuration.last.availability==ReloadGame::Availability::Cutscene,
            "dialog/positional camera pauses physical reload without relying on player +88");
    }
    cameraControl.Mode(2);Run();Require(configuration.last.gameplay,"physical reload resumes with the owned player camera");
    const int magazineReserve=configuration.last.reserve;
    Request(100,1,magazineReserve,true);configuration.command.worldDelta=6;configuration.command.resourcesReady=false;Run();
    Require(!configuration.accepted&&configuration.last.count==7,"missing magazine model allowed an ammo debit");
    configuration.command.resourcesReady=true;Run();Require(configuration.accepted,"persistent magazine transfer rejected");
    configuration.command={};Run();Require(configuration.last.count==1&&configuration.last.reserve==magazineReserve&&configuration.last.chamber,
        "ejection must keep chamber ammo and leave reserve unchanged");
    Request(101,7,magazineReserve,true);configuration.command.worldDelta=-5;Run();Require(!configuration.accepted,"incorrect world ammunition delta accepted");
    configuration.command.worldDelta=-6;Run();Require(configuration.accepted,"persistent magazine insertion rejected");
    configuration.command={};Run();
    const auto beforeForeignHands=handsTickCalls;
    HANDLE worker=CreateThread(nullptr,0,AnotherThread,nullptr,0,nullptr);Require(worker,"worker thread creation");
    Require(WaitForSingleObject(worker,10000)==WAIT_OBJECT_0,"worker thread test");CloseHandle(worker);
    Require(handsTickCalls==beforeForeignHands,"hands callback escaped original player thread");
    // NativeFrame's recorder intentionally runs on any caller; only adapter
    // callbacks/commits stay on the captured original game thread.
    nativeThread=GetCurrentThreadId();
    ReloadGame::SetEnabled(false);reload(player,otherWeapon);chamber(player,otherWeapon);
    const auto priorHandsTick=handsTickCalls;Run();Require(handsTickCalls==priorHandsTick+1,"F5 reload toggle disabled hands update bridge");
    Require(nativeReloads==3 && nativeChambers==3 && !ReloadGame::Snapshot().managed,"disable did not immediately restore native actions");
    Require(nativeFrames>10 && hideCalls>0 && commitCalls>=8,"native original / visual / acknowledgment fixture did not execute");
    refWeapon=reinterpret_cast<uintptr_t>(weapon);Pointer(data,0xA40,player);cameraControl.Mode(2);
    Put(player,0x3A8,std::uint32_t(1));Put(player,0x3AC,std::uint8_t(1));
    Put(player,0x328,std::uint32_t(3));Put(player,0x32C,std::uint8_t(1));
    buttonState={};buttonState.player=reinterpret_cast<std::uintptr_t>(player);buttonState.enabled=1;
    buttonState.tick=buttonState.rawTick=GetTickCount();buttonState.rawValidMask=3;
    buttonState.weapon[1].ref=1;buttonState.weapon[0].ref=3;
    buttonState.weapon[0].tick=buttonState.weapon[1].tick=GetTickCount();
    ReloadGame::SetButtonReload(true,ButtonState);const auto beforeButton=nativeReloads;
    reload(player,weapon);reload(player,otherWeapon);
    Require(nativeReloads==beforeButton+2,"button mode preserves native reload animations, including the engine dual-weapon path");
    chamber(player,weapon);Require(nativeChambers==4,"button mode must retain native chamber operation");
    reload(otherPlayer,weapon);Require(nativeReloads==beforeButton+3,"button mode must preserve another actor's native action");
    buttonState.rawTick=GetTickCount()-101;reload(player,weapon);
    Require(nativeReloads==beforeButton+4,"stale tracking must release native reload interception");buttonState.rawTick=GetTickCount();
    cameraControl.Mode(7);reload(player,weapon);Require(nativeReloads==beforeButton+5,"dialog/scripted reload remains native");cameraControl.Mode(2);
    buttonState.rawValidMask=0;reload(player,weapon);Require(nativeReloads==beforeButton+6,"lost controller input releases interception");buttonState.rawValidMask=3;
    ReloadGame::SetButtonReload(false,nullptr);reload(player,weapon);Require(nativeReloads==beforeButton+7,"disabling button policy restores native reload");
    std::printf("reload_game_test: PASS (x86 thiscall hooks, identity/lifecycle, game thread, ammo/rollback and native button reload animation passthrough)\n");
    // Native ammo transactions for live-round extraction and floor supply.
    ReloadGame::SetEnabled(true);configuration.command={};configuration.manage=true;
    Put(player,0x32C,std::uint8_t(0));Put(player,0x328,std::uint32_t(0));
    Put(weapon,0x94,4);Put(weapon,0x98,std::uint8_t(1));reserveCount=10;Run();
    Request(1000,3,10,false);configuration.command.ejectedRounds=1;configuration.command.worldDelta=1;Run();
    Require(configuration.accepted,"live chamber round removal was rejected");
    configuration.command={};Run();
    const auto beforeForged=setCalls;
    Request(1001,2,10,false);configuration.command.ejectedRounds=1;configuration.command.worldDelta=1;Run();
    Require(!configuration.accepted&&setCalls==beforeForged,"an empty chamber ejected a forged round");
    configuration.command={};Run();
    Request(1002,3,7,false);configuration.command.floorMagazine=true;configuration.command.floorRounds=3;configuration.command.worldDelta=3;Run();
    Require(configuration.accepted&&reserveCount==7,"floor replacement did not deduct exactly its rounds");
    configuration.command={};Run();
    Request(1003,3,5,false);configuration.command.floorMagazine=true;configuration.command.floorRounds=3;configuration.command.worldDelta=2;Run();
    Require(!configuration.accepted&&reserveCount==7,"floor replacement accepted forged ammo accounting");
    configuration.command={};Run();reserveCount=0;Run();
    Request(1004,3,0,false);configuration.command.floorMagazine=true;configuration.command.floorRounds=7;
    configuration.command.worldDelta=7;configuration.command.testGrantedRounds=7;Run();
    Require(!configuration.accepted,"test ammunition granted without explicit opt-in");
    ReloadGame::SetTestMagazineSupply(true);configuration.command.id=1005;Run();
    Require(configuration.accepted&&reserveCount==0,"full floor magazine with an empty reserve was rejected in test mode");
    configuration.command={};Run();Request(1006,4,0,false);configuration.command.testGrantedRounds=1;Run();
    Require(!configuration.accepted,"test grant increased weapon ammunition outside floor supply");
    ReloadGame::SetTestMagazineSupply(false);
    std::uint64_t pistolCommand=2000;
    for(int type:{2,3,10,11,12,13,14,20,5,6,24,25,27,32,33,34,35,36}){
        Put(itemTemplate,0x160,type);Put(weapon,0x94,4);Put(weapon,0x98,std::uint8_t(1));reserveCount=10;configuration.command={};Run();
        Request(pistolCommand++,1,10,true);configuration.command.worldDelta=3;Run();Require(configuration.accepted,"pistol-specific native magazine ejection rejected");
        configuration.command={};Run();Request(pistolCommand++,4,10,true);configuration.command.worldDelta=-3;Run();Require(configuration.accepted,"pistol-specific native magazine insertion rejected");
        configuration.command={};Run();Request(pistolCommand++,4,15,true);configuration.command.worldDelta=-5;configuration.command.stowMagazine=true;Run();Require(configuration.accepted&&reserveCount==15,"held spare chest stow rejected for stock pistol");
        configuration.command={};Run();
    }
    // Block stock reload for the actual captive owner's held item even before physical ownership is acquired.
    configuration.command={};configuration.manage=false;Put(itemTemplate,0x160,2);Run();
    unsigned char captiveAction[0x18]{};
    Pointer(captiveAction,0,reinterpret_cast<unsigned char*>(image)+0x3923E0);
    Put(captiveAction,4,0x1000000Au);Pointer(captiveAction,8,otherPlayer);Pointer(captiveAction,0x10,player);
    Pointer(player,0x17C,actionManager);Pointer(actionManager,4,captiveAction);Pointer(player,0x1050,nullptr);
    const auto captiveReloads=nativeReloads;reload(player,weapon);
    Require(nativeReloads==captiveReloads,"captive stock reload must not begin before magazine ownership");
    reload(otherPlayer,weapon);reload(player,otherWeapon);
    Require(nativeReloads==captiveReloads+2,"captive reload suppression must not affect foreign actors/items");
    Pointer(actionManager,4,nullptr);reload(player,weapon);
    Require(nativeReloads==captiveReloads+3,"releasing captive restores ordinary reload");
    knownPickup=true;const auto beforePickup=nativeReloads;
    reload(player,weapon);Require(nativeReloads==beforePickup,"a returning physical magazine escaped the pickup-frame reload guard");
    reload(otherPlayer,weapon);reload(player,otherWeapon);
    Require(nativeReloads==beforePickup+2,"pickup-frame guard affected a foreign player or weapon");
    knownPickup=false;reload(player,weapon);
    Require(nativeReloads==beforePickup+3,"the native reload returned after leaving the immersive view");
    configuration.command={};configuration.manage=false;configuration.requestNative=true;
    Put(itemTemplate,0x160,6);Put(weapon,0x94,0);reserveCount=21;
    const auto directReloads=nativeReloads;Run();
    Require(configuration.nativeAccepted&&nativeReloads==directReloads+1,"direct right rifle reload calls native animation without a synthetic R/menu command");
    Require(!ReloadGame::RequestNativeReload(configuration.last),"native reload cannot be requested outside the safe game-thread callback");
    Put(itemTemplate,0x160,2);Run();Require(!configuration.nativeAccepted,"physical pistol magazine ownership is not bypassed by rifle reload fallback");
    Put(player,0x328,std::uint32_t(3));Put(player,0x32C,std::uint8_t(1));
    Put(otherWeapon,0x94,0);Put(otherWeapon,0xA8,2);
    ReloadGame::SetEnabled(false);
    dualReloadHand=0;dualReloadRef=3;Run();
    Require(dualReloadAccepted&&reloadedWeapon==otherWeapon,"explicit X targets the left native instance");
    dualReloadHand=1;dualReloadRef=1;Run();
    Require(dualReloadAccepted&&reloadedWeapon==weapon,"explicit A targets the right native instance");
    dualReloadRef=3;Run();Require(!dualReloadAccepted,"stale or wrong hand cannot reload another gun");
    ReloadGame::SetEnabled(true);
    configuration.requestNative=false;
    const auto beforePhysicalDual=nativeReloads;
    const int beforeDualReserve=reserveCount;
    for(auto* gun:{weapon,otherWeapon}){
        Put(gun,0x94,7);Put(gun,0x98,std::uint8_t(1));
    }
    dualReloadHand=0;dualReloadRef=3;Run();
    int left=0,right=0;
    std::memcpy(&left,otherWeapon+0x94,sizeof(left));std::memcpy(&right,weapon+0x94,sizeof(right));
    Require(dualReloadAccepted&&configuration.last.dualMagazineEject&&configuration.last.weaponHand==0&&
        configuration.accepted&&left==1&&right==7&&reserveCount==beforeDualReserve+6,
        "immersive X ejects a full left magazine, keeping the chamber and the right weapon unchanged");
    dualReloadHand=1;dualReloadRef=1;Run();
    std::memcpy(&left,otherWeapon+0x94,sizeof(left));std::memcpy(&right,weapon+0x94,sizeof(right));
    Require(dualReloadAccepted&&configuration.last.dualMagazineEject&&configuration.last.weaponHand==1&&
        configuration.accepted&&left==1&&right==1&&reserveCount==beforeDualReserve+12,
        "immersive A ejects the right magazine without refilling either receiver");
    dualReloadHand=2;Run();
    reload(player,weapon);reload(player,otherWeapon);
    Require(nativeReloads==beforePhysicalDual,"empty dual receivers remain protected from native refill on later ticks");
    dualReloadHand=2;Put(player,0x328,std::uint32_t(0));Put(player,0x32C,std::uint8_t(0));
    configuration.requestNative=false;configuration.manage=false;Put(weapon,0x94,0);Run();
    // Real x86 return PCs for both automatic producers and the explicit command.
    // This catches the firing-controller path that escaped the original guard.
    auto callAt=[&](uintptr_t returnRva){
        const unsigned char code[]{0x8b,0x4c,0x24,0x04,0x8b,0x44,0x24,0x08,0x50,0xb8,0,0,0,0,0xff,0xd0,0xc3};
        auto* call=image+returnRva-16;std::memcpy(call,code,sizeof(code));
        const auto address=reinterpret_cast<uintptr_t>(image+0x1FBBB0);std::memcpy(call+10,&address,4);
        FlushInstructionCache(GetCurrentProcess(),call,sizeof(code));
        return reinterpret_cast<void(__cdecl*)(void*,void*)>(call);
    };
    const auto playerAutomatic=callAt(0x23E7F5),firingAutomatic=callAt(0x2307E9),manual=callAt(0x234EAC);
    for(const auto automatic:{playerAutomatic,firingAutomatic}){
        Put(player,0x3AC,std::uint8_t(1));Put(player,0x3A8,std::uint32_t(1));
        Put(player,0x32C,std::uint8_t(0));Put(player,0x328,std::uint32_t(0));
        Put(weapon,0x94,0);ReloadGame::SetEnabled(true);Run();
        const auto baseline=nativeReloads;ReloadGame::SetAutoReload(false);
        automatic(player,weapon);Require(nativeReloads==baseline,"empty automatic producer is suppressed");
        manual(player,weapon);Require(nativeReloads==baseline+1,"native manual command remains available at zero rounds");
        reload(player,weapon);Require(nativeReloads==baseline+2,"direct button reload remains available at zero rounds");
        Put(weapon,0x94,2);automatic(player,weapon);Require(nativeReloads==baseline+3,"automatic suppression requires an empty magazine");
        Put(weapon,0x94,0);automatic(otherPlayer,weapon);Require(nativeReloads==baseline+4,"another actor is never suppressed");
        automatic(player,otherWeapon);Require(nativeReloads==baseline+5,"an item not held by this player is never suppressed");
        Put(player,0x3AC,std::uint8_t(0));automatic(player,weapon);
        Require(nativeReloads==baseline+6,"an inactive item is never suppressed");
        Put(player,0x32C,std::uint8_t(1));Put(player,0x328,std::uint32_t(1));
        automatic(player,weapon);Require(nativeReloads==baseline+6,"left-hand automatic reload also respects opt-out");
        cameraControl.Mode(7);automatic(player,weapon);
        Require(nativeReloads==baseline+7,"scripted camera reload is never suppressed");cameraControl.Mode(2);
        ReloadGame::SetEnabled(false);Run();automatic(player,weapon);
        Require(nativeReloads==baseline+7,"button-only reload profile also respects auto reload opt-out");
        ReloadGame::SetAutoReload(true);automatic(player,weapon);
        Require(nativeReloads==baseline+8,"default automatic reload is restored for each producer");
        Put(player,0x3AC,std::uint8_t(1));Put(player,0x3A8,std::uint32_t(2));
        ReloadGame::SetEnabled(true);Run();
        automatic(player,weapon);
        Require(nativeReloads==baseline+8,"with physical reload enabled, the two-hand fallback must not hide the other weapon");
    }
    {
        unsigned char heldCaptive[0x9DA]{};
        uintptr_t captiveTable[0x124/4]{};
        captiveTable[0x120/4]=reinterpret_cast<uintptr_t>(image)+0xE7770;
        Pointer(heldCaptive,0,captiveTable);
        Put(heldCaptive,0x9D9,std::uint8_t(4));
        Pointer(player,0x1050,heldCaptive);
        Put(player,0x3AC,std::uint8_t(1));Put(player,0x3A8,1u);
        Put(player,0x32C,std::uint8_t(0));Put(player,0x328,0u);
        Put(weapon,0x94,1);ReloadGame::SetAutoReload(true);ReloadGame::SetEnabled(false);Run();
        Put(weapon,0x94,0);Pointer(player,0x1050,nullptr);
        const auto baseline=nativeReloads;
        playerAutomatic(player,weapon);firingAutomatic(player,weapon);
        Require(nativeReloads==baseline,"both automatic producers leave the shield weapon empty during release");
        manual(player,weapon);Require(nativeReloads==baseline+1,"explicit reload is available immediately after release");
        Put(weapon,0x94,3);Run();Put(weapon,0x94,0);
        playerAutomatic(player,weapon);
        Require(nativeReloads==baseline+2,"later empty magazines respect the player's ordinary automatic setting");
    }
    // A's filtered gesture injects R, but the native control update can issue
    // the resulting request from the very same PC as empty-trigger reload.
    // Authorize exactly one item, not that PC or a whole timeout window.
    ReloadGame::SetAutoReload(false);ReloadGame::SetEnabled(false);
    Put(player,0x3AC,std::uint8_t(1));Put(player,0x3A8,std::uint32_t(1));
    Put(player,0x32C,std::uint8_t(0));Put(player,0x328,std::uint32_t(0));Put(weapon,0x94,0);Run();
    const auto hero=reinterpret_cast<uintptr_t>(player);
    Require(!ReloadGame::AuthorizeManualReload(2,hero,1)&&!ReloadGame::AuthorizeManualReload(1,0,1)&&
        !ReloadGame::AuthorizeManualReload(1,reinterpret_cast<uintptr_t>(otherPlayer),1)&&
        !ReloadGame::AuthorizeManualReload(1,hero,3),"manual notice rejects version/actor/item mismatches");
    const auto explicitBase=nativeReloads;
    firingAutomatic(player,weapon);Require(nativeReloads==explicitBase,"empty trigger remains blocked before A");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"accepted A gesture publishes the held item request");
    firingAutomatic(otherPlayer,weapon);Require(nativeReloads==explicitBase+1,"other actors preserve their own reload and cannot consume A");
    firingAutomatic(player,weapon);Require(nativeReloads==explicitBase+2,"A reload reaches native control at the otherwise automatic call site");
    firingAutomatic(player,weapon);playerAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+2,"the manual exception is consumed once across both automatic producers");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"another A gesture is allowed");
    manual(player,weapon);playerAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+3,"a native manual command also consumes its notice instead of leaving a stale automatic grant");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"publish before a busy native action");
    Put(weapon,0xA1,std::uint8_t(1));Run();firingAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+3,"a busy control update cannot consume the queued manual exception");
    Put(weapon,0xA1,std::uint8_t(0));Run();
    firingAutomatic(player,weapon);Require(nativeReloads==explicitBase+4,"a queued manual request survives the native busy callback");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"publish before replacing the held item");
    Put(player,0x3A8,std::uint32_t(3));Put(otherWeapon,0x94,0);firingAutomatic(player,otherWeapon);
    Put(player,0x3A8,std::uint32_t(1));firingAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+4,"changing the held reference cancels A instead of reviving it after another handoff");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"publish before selecting an already loaded item");
    Put(player,0x3A8,std::uint32_t(3));Run(); // No reload call for this item is necessary to cancel the old request.
    Put(player,0x3A8,std::uint32_t(1));Run();firingAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+4,"ordinary native updates cancel old A even when the replacement item never attempts reload");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"publish before a scene change");
    Pointer(image,0x4BA0C0,otherPlayer);playerAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+4,"reference-pool replacement cancels a previous scene's manual grant");
    Pointer(image,0x4BA0C0,data);playerAutomatic(player,weapon);
    Require(nativeReloads==explicitBase+4,"an invalidated manual grant cannot be revived by a matching old scene");
    Require(ReloadGame::AuthorizeManualReload(1,hero,1),"publish an expiring request");
    // Sleep(1010) can advance Windows' coarse GetTickCount by exactly 1000,
    // which is still inside the request's inclusive lifetime. Wait using the
    // same measured clock as the guard, starting after authorization.
    const DWORD expiryWaitStart=GetTickCount();
    while(GetTickCount()-expiryWaitStart<=1000)Sleep(1);
    firingAutomatic(player,weapon);Require(nativeReloads==explicitBase+4,"an unhandled A request expires rather than permitting future automatic reload");
    SetupObject(ammoTemplate,0x3A3000);SetupObject(returnedAmmo,0x3A4000);
    Pointer(engine,0x90,baseGeom);Pointer(ammoInventory,0x24,player);
    Pointer(image+0x390E8C,0x100,image+0xE6FC0);
    Pointer(image+0x3A3000,0x264,image+0x10E950);
    Pointer(image+0x3A4000,0x298,image+0x10EDD0);Pointer(image+0x3A4000,0x2B8,image+0x307DC0);
    Pointer(image+0x3A4000,0x25C,image+0x114000);
    Jump(0xE6FC0,reinterpret_cast<void*>(&FindInventory));Jump(0x114100,reinterpret_cast<void*>(&MakeAmmo));
    Jump(0xE5BC0,reinterpret_cast<void*>(&AmmoRef));Jump(0x307DC0,reinterpret_cast<void*>(&AmmoCount));
    Jump(0x114000,reinterpret_cast<void*>(&HideAmmo));Jump(0x10EDD0,reinterpret_cast<void*>(&RemoveAmmo));
    Jump(0x1C5400,reinterpret_cast<void*>(&AddAmmo));FlushInstructionCache(GetCurrentProcess(),image,0x4BC000);
    const auto originalReserve=reserveCount;
    roundsToReturn=2;
    Require(!ReloadGame::ReturnCartridges(hero,40,2),"game inventory cannot be credited outside its update");
    configuration.command.valid=true;Run();configuration.command={};
    Require(!refundCalls&&roundsToReturn==2,"an ammo command and a refund do not mutate the same frame");
    Put(player,0x3A8,std::uint32_t(0));
    Put(gui,0x31C,1u);Run();Put(gui,0x31C,0u);
    Require(!refundCalls&&roundsToReturn==2,"refund waits until the menu closes");
    rejectAmmo=true;Run();rejectAmmo=false;
    Require(refundCalls==1&&refundDiscards==1&&roundsToReturn==2&&reserveCount==originalReserve,"failed AddItem leaves the exact refund pending");
    Run();Run();
    Require(refundCalls==2&&!roundsToReturn&&reserveCount==originalReserve+2,"refund does not require the revolver to remain equipped and credits once");
    MH_Uninitialize();VirtualFree(image,0,MEM_RELEASE);return 0;
}
