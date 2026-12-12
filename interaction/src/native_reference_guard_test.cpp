#define INTERACTION_GAME_TEST
#define INTERACTION_REF_GUARD_TEST
#include "interaction_game.cpp"
#include <array>
#include <cassert>
#include <cstdio>
namespace {
unsigned nativeCalls=0;
void* __cdecl Native(std::uint32_t){++nativeCalls;return reinterpret_cast<void*>(0x1234);}
unsigned integrations=0;
void __fastcall NativeIntegrate(void* system,void*,float elapsed){assert(system==reinterpret_cast<void*>(0x1234)&&elapsed==.0125f);++integrations;}
void Stub(unsigned char* image,std::uintptr_t rva,void* function){
    std::memset(image+rva,0x90,5);image[rva+5]=0xE9;
    const auto jump=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(function)-reinterpret_cast<std::uintptr_t>(image+rva+10));
    std::memcpy(image+rva+6,&jump,4);
}
using Call=void* (__cdecl*)(std::uint32_t);
Call Site(unsigned char* image,std::uintptr_t callRva){
    const auto start=callRva-17;
    const unsigned char push[]={0xFF,0x74,0x24,0x04};std::memcpy(image+start,push,sizeof(push));
    std::memset(image+start+4,0x90,13);
    image[callRva]=0xE8;
    const auto relative=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&InteractionGame::GuardResolve)-reinterpret_cast<std::uintptr_t>(image+callRva+5));
    std::memcpy(image+callRva+1,&relative,4);
    const unsigned char tail[]={0x83,0xC4,0x04,0xC3};std::memcpy(image+callRva+5,tail,sizeof(tail));
    return reinterpret_cast<Call>(image+start);
}
}
int main(){
    auto* image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(image);
    std::array<std::uintptr_t,8> buffer{},pool{};buffer[3]=reinterpret_cast<std::uintptr_t>(pool.data());pool[2]=0x31B0;
    const auto pointer=reinterpret_cast<std::uintptr_t>(buffer.data());std::memcpy(image+0x4BA0C0,&pointer,4);
    InteractionGame::executable=reinterpret_cast<std::uintptr_t>(image);InteractionGame::originalResolve=Native;
    const auto script=Site(image,0x1A0C01),other=Site(image,0x1A0C61);
    assert(script(0x4337FF00)==nullptr&&nativeCalls==0);
    assert(script(0x40000000u+(0x31B0u-1)*0x70u)==reinterpret_cast<void*>(0x1234)&&nativeCalls==1);
    assert(script(0x20C3)==reinterpret_cast<void*>(0x1234)&&nativeCalls==2);
    assert(other(0x4337FF00)==reinterpret_cast<void*>(0x1234)&&nativeCalls==3);
    const auto stats=InteractionGame::Snapshot();assert(stats.guardedReferences==1&&stats.lastGuardedReference==0x4337FF00);
    // Install both real MinHook trampolines in one image. The gravity hook's
    // thiscall float must arrive unchanged, and unassisted systems run once.
    Stub(image,0xE5BE0,reinterpret_cast<void*>(&Native));
    Stub(image,0x16D880,reinterpret_cast<void*>(&NativeIntegrate));
    NativeHookBatch hooks;
    assert(MH_Initialize()==MH_OK&&InteractionGame::QueueReferenceGuard(hooks)&&
        InteractionGame::QueueThrowHook(hooks)&&hooks.Enable());
    reinterpret_cast<Call>(image+0xE5BE0)(0x20C3);
    reinterpret_cast<InteractionGame::IntegrateFn>(image+0x16D880)(reinterpret_cast<void*>(0x1234),.0125f);
    assert(nativeCalls==4&&integrations==1);
    assert(MH_DisableHook(MH_ALL_HOOKS)==MH_OK&&MH_Uninitialize()==MH_OK);
    VirtualFree(image,0,MEM_RELEASE);
    std::puts("Script REF guard x86 ABI PASS: exact dump argument, valid pool boundary, ordinary refs and unrelated engine callers.");
}
