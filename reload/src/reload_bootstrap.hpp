#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cwchar>

// Immutable launch options. The launcher publishes them before LoadLibrary and
// holds the mapping until the game reports worker/hook readiness. This also
// works when attaching to an already running game whose environment is fixed.
namespace ReloadBootstrap {
constexpr std::uint32_t Magic=0x524C424D,Version=1,DebugFlag=1;
struct Options {
    std::uint32_t magic=Magic,version=Version,bytes=sizeof(Options);
    std::uint32_t gamePid=0,launcherPid=0,flags=0;
};
static_assert(sizeof(Options)==24,"Reload bootstrap ABI changed");
inline bool MappingName(DWORD pid,wchar_t* out,std::size_t count) {
    if(!pid||!out||count<2)return false;
    const int length=std::swprintf(out,count,L"Local\\BloodMoneyReloadBootstrap-%lu",pid);
    return length>0&&static_cast<std::size_t>(length)<count;
}
inline bool Read(DWORD pid,Options& out) {
    wchar_t name[96]{};if(!MappingName(pid,name,96))return false;
    const auto mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);if(!mapping)return false;
    const auto view=static_cast<const Options*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(Options)));
    bool valid=false;
    if(view){
        MemoryBarrier();const Options copy=*view;MemoryBarrier();
        valid=copy.magic==Magic&&copy.version==Version&&copy.bytes==sizeof(copy)&&
            copy.gamePid==pid&&copy.launcherPid&&(copy.flags&~DebugFlag)==0;
        if(valid)out=copy;
        UnmapViewOfFile(view);
    }
    CloseHandle(mapping);return valid;
}
}
