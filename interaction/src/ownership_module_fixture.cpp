#include "../../src/interaction_bridge.hpp"
namespace { InteractionBridge::ReadState reader=nullptr; }
using ManualReloadAuthorizer=BOOL(__cdecl*)(std::uint32_t,std::uintptr_t,std::uint32_t);
namespace { ManualReloadAuthorizer manualAuthorizer=nullptr; }
extern "C" __declspec(dllexport) void __cdecl SetReader(InteractionBridge::ReadState value){reader=value;}
extern "C" __declspec(dllexport) void __cdecl SetManualReloadAuthorizer(ManualReloadAuthorizer value){manualAuthorizer=value;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_AuthorizeManualReload(
    std::uint32_t version,std::uintptr_t player,std::uint32_t ref){
    return manualAuthorizer?manualAuthorizer(version,player,ref):FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetInteractionState(InteractionBridge::State* state){return reader?reader(state):FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetInteractionState(InteractionBridge::State* state){return reader?reader(state):FALSE;}
BOOL WINAPI DllMain(HINSTANCE,DWORD,LPVOID){return TRUE;}
