#include "post_filter_temporal.hpp"
#include "game_address.hpp"
#include "MinHook.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>

namespace PostFilterTemporal {
namespace {
static_assert(sizeof(void*)==4,"The native Post Filter adapter is x86.");
constexpr std::uintptr_t HistoryRva=0xABFC0;
constexpr std::size_t CoefficientOffset=0x18,ResetOffset=0x1A0;
using History=void (__thiscall*)(void*);
History original=nullptr;
Active active=nullptr;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},suppressed{0},restored{0},rejected{0},failures{0};

// Read from the reference/Eidos EXEs, the Steam runtime image and the normally
// launched retail 1.0 runtime. All four have the SAME object members and ABI:
//   fld [self+18]; ... if zero set [self+1A0]=1 and return;
//   if [self+1A0] != 0 skip blend, set it to 0, copy current to history +14C.
// Only the absolute address of the native zero constant differs in this entry.
constexpr unsigned char LegacyEntry[]{
    0xD9,0x05,0x74,0x29,0x75,0,0x83,0xEC,0x24,0x56,0x8B,0xF1,0xD9,0x46,0x18,
    0xDA,0xE9,0xDF,0xE0,0xF6,0xC4,0x44,0x7A,0x0F,0xC7,0x86,0xA0,1,0,0,1,0,0,0,
    0x5E,0x83,0xC4,0x24,0xC3,0x8B,0x86,0xA0,1,0,0,0x85,0xC0,0x0F,0x85,0x73,1,0,0};
constexpr unsigned char PortEntry[]{
    0xD9,0x05,0x74,0x19,0x75,0,0x83,0xEC,0x24,0x56,0x8B,0xF1,0xD9,0x46,0x18,
    0xDA,0xE9,0xDF,0xE0,0xF6,0xC4,0x44,0x7A,0x0F,0xC7,0x86,0xA0,1,0,0,1,0,0,0,
    0x5E,0x83,0xC4,0x24,0xC3,0x8B,0x86,0xA0,1,0,0,0x85,0xC0,0x0F,0x85,0x73,1,0,0};
constexpr unsigned char ResetBranch[]{0xC7,0x86,0xA0,1,0,0,0,0,0,0,0x8B,0x86,0x4C,1,0,0};

bool Signature(std::uintptr_t exe){
    const auto kind=GameAddress::SelectedKind();
    const unsigned char* expected=nullptr;
    // Eidos 957fe973 maps HistoryRva to 0xABFF0. Its complete entry and
    // +0x1A8 reset branch are byte-identical to legacy, including zero=752974.
    if(kind==GameProfile::Kind::Legacy||kind==GameProfile::Kind::Eidos12)expected=LegacyEntry;
    else if(kind==GameProfile::Kind::SteamPacked||kind==GameProfile::Kind::Retail10)expected=PortEntry;
    else return false;
    const auto at=GameAddress::At(exe,HistoryRva);
    if(!at)return false;
    unsigned char entry[sizeof(LegacyEntry)]{},branch[sizeof(ResetBranch)]{};SIZE_T got=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),entry,sizeof(entry),&got)&&got==sizeof(entry)&&
        !std::memcmp(entry,expected,sizeof(entry))&&
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at+0x1A8),branch,sizeof(branch),&got)&&got==sizeof(branch)&&
        !std::memcmp(branch,ResetBranch,sizeof(branch));
}

template<class T> bool Read(std::uintptr_t at,T& value){
    SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);
}
bool Write(std::uintptr_t at,std::uint32_t value){
    SIZE_T put=0;return at&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&put)&&put==sizeof(value);
}
struct ResetScope {
    std::uintptr_t at=0;std::uint32_t saved=0;
    explicit ResetScope(void* object){
        if(!active||!active())return;
        const auto self=reinterpret_cast<std::uintptr_t>(object);float coefficient=0;
        if(!Read(self+CoefficientOffset,coefficient)||!std::isfinite(coefficient)||coefficient<0||coefficient>1||
           !Read(self+ResetOffset,saved)||saved>1){++rejected;return;}
        if(coefficient==0)return; // Native temporal pass is already disabled.
        if(!Write(self+ResetOffset,1)){++failures;return;}
        at=self+ResetOffset;++suppressed;
    }
    ~ResetScope(){if(at){if(Write(at,saved))++restored;else ++failures;}}
};
void __fastcall Hook(void* object,void*){
    ++calls;
    ResetScope reset(object);
    original(object);
}
}

bool Install(std::uintptr_t exe,Active read){
    if(!exe||!read||original||!Signature(exe))return false;
    auto* target=reinterpret_cast<void*>(GameAddress::At(exe,HistoryRva));
    if(MH_CreateHook(target,reinterpret_cast<void*>(&Hook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    active=read;
    if(MH_EnableHook(target)==MH_OK){installed=true;return true;}
    MH_RemoveHook(target);original=nullptr;active=nullptr;return false;
}
Stats Snapshot(){return {installed.load(),calls.load(),suppressed.load(),restored.load(),rejected.load(),failures.load()};}
}
