#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace SceneEffectCleanup {
inline bool Install(std::uintptr_t steamBase) {
    constexpr std::uintptr_t branchRva=0x7DB1E;
    constexpr unsigned breakpoint=15;
    constexpr unsigned char expected[]={
        0x56,0x55,0x8B,0xCF,0xE8,0x89,0xFD,0xFF,0xFF,0x8B,0xF0,0x85,0xF6,0x75,0x14,
        0xCC,0x68,0x00,0x00,0x40,0x00,0x50,0x8B,0xCD,0xE8,0xF5,0x64,0xFB,0xFF,
        0x5E,0x5F,0x5D,0xC2,0x04,0x00,
    };
    static_assert(expected[breakpoint]==0xCC);
    const auto process=GetCurrentProcess();
    auto* branch=reinterpret_cast<unsigned char*>(steamBase+branchRva);
    unsigned char actual[sizeof(expected)]{};
    if(!steamBase||!ReadProcessMemory(process,branch,actual,sizeof(actual),nullptr)||
       std::memcmp(actual,expected,sizeof(actual))!=0)return false;

    // When the registration is gone, the instructions after INT3 already
    // clear the stale geometry flag and return. Keep both native paths intact.
    auto* instruction=branch+breakpoint;
    DWORD protect=0,unused=0;
    if(!VirtualProtect(instruction,1,PAGE_EXECUTE_READWRITE,&protect))return false;
    *instruction=0x90;
    FlushInstructionCache(process,instruction,1);
    VirtualProtect(instruction,1,protect,&unused);
    return true;
}
}
