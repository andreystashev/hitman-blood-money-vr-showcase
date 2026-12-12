#pragma once
#include "d3d9_on12_api.hpp"
#include "game_address.hpp"
#include <initializer_list>

// The native streaming rings already use DISCARD when their write cursor
// wraps. Start a fresh allocation at the next rendered update on D3D9On12,
// where an append can otherwise wait on preceding draws using the allocation.
namespace NativeStreamBuffers {
inline void AfterDraw(IDirect3DDevice9* device){
    thread_local IDirect3DDevice9* checked=nullptr;
    thread_local std::uintptr_t sharedSlot=0;
    if(checked!=device){
        checked=device;sharedSlot=0;
        if(!device)return;
        Device9On12* bridge=nullptr;
        if(FAILED(device->QueryInterface(iid9on12,reinterpret_cast<void**>(&bridge)))||!bridge)return;
        bridge->Release();
        sharedSlot=GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),0x50AF20);
    }
    if(!sharedSlot)return;
    const auto read=[](std::uintptr_t at,auto& value){
        SIZE_T bytes=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
    };
    std::uintptr_t shared=0,rings[3]{};
    if(!read(sharedSlot,shared)||!shared||!read(shared+0x1C,rings))return;
    struct Ring {
        std::uintptr_t buffer,locked;
        unsigned length,offset;
        unsigned char discard;
    };
    static_assert(offsetof(Ring,discard)==0x10);
    // The measured waits are on the shared dynamic vertex buffer and the
    // 32-bit index ring. The unrelated static shared buffers keep their ABI.
    for(unsigned i:{0u,2u}){
        Ring ring{};
        if(!rings[i]||!read(rings[i],ring)||!ring.buffer||ring.locked||ring.discard||
           ring.length!=(i==0?0x80000u:0x20000u)||!ring.offset||ring.offset>ring.length)continue;
        constexpr unsigned char discard=1;
        WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(rings[i]+offsetof(Ring,discard)),&discard,sizeof(discard),nullptr);
    }
}
}
