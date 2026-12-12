#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include "MinHook.h"
#include "hands_native_laser.hpp"
static_assert(sizeof(void*)==4,"Native laser adapter requires x86");
namespace HandsNativeLaser {namespace {
constexpr std::uintptr_t kDisplay=0x252270,kSubmit=0x252220,kFlags=0x33FC0;
using Display=bool(__thiscall*)(void*,void*,void*);
using Submit=void(__thiscall*)(void*,const float*,const float*);
using Flags=void(__thiscall*)(void*,unsigned,unsigned);
Display original=nullptr;ReadFrame readFrame=nullptr;
std::uintptr_t executable=0;
std::atomic<bool> installed{false};
std::atomic<unsigned long> draws{0},rays[2]{},rejected{0};
thread_local bool inDisplay=false;
bool Read(std::uintptr_t p,void* out,SIZE_T n){SIZE_T got=0;return p&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(p),out,n,&got)&&got==n;}
template<class T>bool Read(std::uintptr_t p,T& out){return Read(p,&out,sizeof(out));}
bool Writable(std::uintptr_t p,SIZE_T n){MEMORY_BASIC_INFORMATION m{};return VirtualQuery(reinterpret_cast<void*>(p),&m,sizeof(m))&&m.State==MEM_COMMIT&&!(m.Protect&(PAGE_GUARD|PAGE_NOACCESS))&&
    (m.Protect&(PAGE_READWRITE|PAGE_EXECUTE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_WRITECOPY))&&p+n>=p&&p+n<=reinterpret_cast<std::uintptr_t>(m.BaseAddress)+m.RegionSize;}
bool Signature(std::uintptr_t rva,const unsigned char* expected,SIZE_T n){unsigned char b[32]{};return n<=sizeof(b)&&Read(GameAddress::At(executable,rva),b,n)&&!std::memcmp(b,expected,n);}
bool Finite(const float* v){return std::isfinite(v[0])&&std::isfinite(v[1])&&std::isfinite(v[2]);}
struct Exclusion {
    std::uintptr_t geom[3]{};unsigned before[3]{},count=0;
    explicit Exclusion(const Frame& f){
        const std::uintptr_t objects[]{f.player,f.weapons[0],f.weapons[1]};
        for(auto object:objects){std::uintptr_t g=0;unsigned flags=0;
            if(!object||!Read(object+4,g)||!g||!Read(g+0x3C,flags))continue;
            bool duplicate=false;for(unsigned i=0;i<count;++i)duplicate=duplicate||geom[i]==g;
            if(duplicate)continue;geom[count]=g;before[count++]=flags&2u;
            reinterpret_cast<Flags>(GameAddress::At(executable,kFlags))(reinterpret_cast<void*>(g),0,2u);
        }
    }
    ~Exclusion(){while(count){--count;reinterpret_cast<Flags>(GameAddress::At(executable,kFlags))(reinterpret_cast<void*>(geom[count]),before[count],before[count]?0u:2u);}}
};
bool __fastcall Draw(void* object,void*,void* first,void* second){
    if(inDisplay)return original(object,first,second);
    Frame f{};std::uintptr_t table=0;unsigned count=0;
    const auto p=reinterpret_cast<std::uintptr_t>(object);
    // Do not redirect another effect that happens to use the same method.
    if(!readFrame||!Read(p,table)||table!=GameAddress::At(executable,0x39CCF4)||
       !readFrame(f)||!f.configured)return original(object,first,second);
    if(!Read(p+0x54,count)||count>4||!Writable(p+0x54,4+4*24)||!Writable(p+0x10,1)){
        ++rejected;return true;
    }
    inDisplay=true;struct Guard{~Guard(){inDisplay=false;}} guard;
    const unsigned zero=0;std::memcpy(reinterpret_cast<void*>(p+0x54),&zero,4);
    unsigned added=0;
    for(unsigned h=0;h<2;++h)if((f.mask&(1u<<h))&&Finite(f.start[h])&&Finite(f.end[h])){
        reinterpret_cast<Submit>(GameAddress::At(executable,kSubmit))(object,f.start[h],f.end[h]);++rays[h];++added;
    }
    unsigned char hidden=0;Read(p+0x10,hidden);
    // +10 is native hidden state (0 = visible). A left-only laser must also
    // work when the stock right-hand updater hid this shared effect.
    if(added)*reinterpret_cast<unsigned char*>(p+0x10)=0;
    struct Visibility {std::uintptr_t p;unsigned char hidden;~Visibility(){*reinterpret_cast<unsigned char*>(p+0x10)=hidden;}} visibility{p,hidden};
    Exclusion exclude(f);++draws;
    return original(object,first,second);
}
}
bool Install(std::uintptr_t base,ReadFrame reader){
    if(installed)return base==executable&&reader==readFrame;
    if(!base||!reader)return false;executable=base;
    constexpr unsigned char display[]{0x81,0xEC,0xE0,0,0,0,0x53,0x57,0x8B,0xF9,0x8B,0x47,0x14};
    constexpr unsigned char submit[]{0x8B,0x41,0x54,0x83,0xC1,0x54,0x83,0xEC,0x18,0x83,0xF8,0x04,0x73,0x38};
    constexpr unsigned char flags[]{0x8B,0x54,0x24,0x04};
    if(!Signature(kDisplay,display,sizeof(display))||!Signature(kSubmit,submit,sizeof(submit))||!Signature(kFlags,flags,sizeof(flags)))return false;
    if(MH_CreateHook(reinterpret_cast<void*>(GameAddress::At(base,kDisplay)),reinterpret_cast<void*>(&Draw),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    readFrame=reader;
    if(MH_EnableHook(reinterpret_cast<void*>(GameAddress::At(base,kDisplay)))!=MH_OK){MH_RemoveHook(reinterpret_cast<void*>(GameAddress::At(base,kDisplay)));readFrame=nullptr;return false;}
    installed=true;return true;
}
bool Installed(){return installed.load();}
Stats Snapshot(){return {installed.load(),draws.load(),{rays[0].load(),rays[1].load()},rejected.load()};}
}
