#include "game_address.hpp"
#include "inventory_weapon_visibility.hpp"
#include <windows.h>
#include <atomic>
#include <cstring>
#include "MinHook.h"
namespace InventoryWeaponVisibility {
namespace {
static_assert(sizeof(void*)==4,"Native inventory visibility is x86.");
using Collect=unsigned (__thiscall*)(void*,void*,void*);
Collect original=nullptr;
Active active=nullptr;
std::uintptr_t executable=0;
std::atomic<unsigned long> queries{0},rejected{0};
thread_local int mirrorPass=-1;
template<class T> bool Read(std::uintptr_t at,T& value){
    SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);
}
unsigned __fastcall Hook(void* entry,void*,void* instances,void* view){
    // Notify/LOD allocation remains native, including for a hidden item.
    // Only the count consumed by this camera's draw-chain builder changes.
    const int previousPass=mirrorPass;
    // The verified native collector already reads this per-pass descriptor.
    const auto mirror=view?static_cast<const unsigned char*>(view)[0x10]:0xffu;
    mirrorPass=mirror<=1?static_cast<int>(mirror):-1;
    const unsigned count=original(entry,instances,view);
    mirrorPass=previousPass;
    if(!count||!active||!active())return count;
    ++queries;
    if(!HeldEntry(executable,reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(view),
        [](std::uintptr_t at,auto& value){return Read(at,value);}))return count;
    ++rejected;return 0;
}
}
bool Install(std::uintptr_t exe,Active read){
    if(!exe||!read||original)return false;
    auto* target=reinterpret_cast<unsigned char*>(GameAddress::At(exe,CollectRva));
    if(std::memcmp(target,CollectSignature,sizeof(CollectSignature)))return false;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&Hook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    executable=exe;active=read;
    if(MH_EnableHook(target)==MH_OK)return true;
    MH_RemoveHook(target);original=nullptr;active=nullptr;executable=0;return false;
}
int MirrorPass(){return mirrorPass;}
Stats Snapshot(){return {queries.load(),rejected.load()};}
}
