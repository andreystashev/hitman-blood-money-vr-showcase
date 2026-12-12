#pragma once
#include "../../src/game_address.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include <atomic>
#include <cstring>
#include "MinHook.h"
#include "native_magazine.hpp"
namespace NativeMagazinePhysics {
using GetVertices=unsigned(__thiscall*)(void*,float*,bool);
inline GetVertices original=nullptr;
inline std::atomic<unsigned long> hulls{0};
inline unsigned __fastcall Hook(void* body,void*,float* vertices,bool forced){
    unsigned count=0;
    if(NativeMagazine::CollisionVertices(reinterpret_cast<std::uintptr_t>(body),vertices,count)){++hulls;return count;}
    return original(body,vertices,forced);
}
inline bool Install(std::uintptr_t exe){
    // Retail CRigidBody::GetVertices, returns two stack arguments (ret 8).
    // Detached rigid-bone meshes cannot use its ordinary mesh reader: the
    // .64 WER crash is at +0x174AC0 during that traversal. Give only our clones
    // the eight corners of the selected native clip's bounds instead.
    const unsigned char prefix[]{0x83,0xEC,0x1C,0x8A,0x44,0x24,0x24,0x84,0xC0,0x55,0x8B,0x6C,0x24,0x24,0x56,0x57,0x8B,0xF9};
    auto* target=reinterpret_cast<void*>(GameAddress::At(exe,0x174900));
    if(!GameSignature::MatchPointer(target,prefix,sizeof(prefix)))return false;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&Hook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    NativeMagazine::SetPhysicsBridgeReady(true);return true;
}
}
