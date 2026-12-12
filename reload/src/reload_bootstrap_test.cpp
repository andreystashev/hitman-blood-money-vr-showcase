#include "reload_bootstrap.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
    using namespace ReloadBootstrap;
    const DWORD pid=GetCurrentProcessId();wchar_t name[96]{};
    assert(!MappingName(0,name,96)&&MappingName(pid,name,96));
    Options out{};out.flags=17;const Options sentinel=out;
    assert(!Read(pid,out)&&!std::memcmp(&out,&sentinel,sizeof(out)));
    const auto mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Options),name);
    assert(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS);
    auto* view=static_cast<Options*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(Options)));assert(view);
    const Options valid{Magic,Version,sizeof(Options),pid,GetCurrentProcessId(),DebugFlag};
    *view=valid;MemoryBarrier();assert(Read(pid,out)&&!std::memcmp(&out,&valid,sizeof(out)));
    Options invalid=valid;invalid.magic^=1;*view=invalid;out=sentinel;assert(!Read(pid,out)&&out.flags==17);
    invalid=valid;invalid.version++;*view=invalid;assert(!Read(pid,out)&&out.flags==17);
    invalid=valid;invalid.bytes--;*view=invalid;assert(!Read(pid,out)&&out.flags==17);
    invalid=valid;invalid.gamePid++;*view=invalid;assert(!Read(pid,out)&&out.flags==17);
    invalid=valid;invalid.launcherPid=0;*view=invalid;assert(!Read(pid,out)&&out.flags==17);
    invalid=valid;invalid.flags=2;*view=invalid;assert(!Read(pid,out)&&out.flags==17);
    *view=valid;view->flags=0;assert(Read(pid,out)&&!out.flags);
    UnmapViewOfFile(view);CloseHandle(mapping);
    assert(!Read(pid,out));
    std::puts("Reload bootstrap mapping: x86/x64 ABI, immutable read-only options, debug flag, PID/version rejection and cleanup: PASS");
    return 0;
}
