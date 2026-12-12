#pragma once
#include "profile.hpp"
#include "game_address.hpp"
#include <cstddef>
#include <cstdint>

namespace GameRuntime {
constexpr std::uintptr_t ImageBase=0x400000;
struct Failure {
    DWORD rva=0;
    const char* reason="not_checked";
    bool exited=false;
};
namespace Detail {
inline bool Reject(Failure* failure,DWORD rva,const char* reason) {
    if(failure)*failure={rva,reason,false};
    return false;
}
struct Word { DWORD rva,value; };
// These immutable table entries and interior instructions establish the native
// address layout without depending on function entries changed by MinHook.
// Verified against the legacy EXE. A recognized packed disk image alone does
// not imply that it has unpacked into this layout.
inline constexpr Word Words[]{
    {0x38DA08,0x5DF0F0}, {0x390F74,0x5EB2C0},
    {0x3A13B4,0x66D570}, {0x3829B4,0x580410},
    {0x381D24,0x573AD0}, {0x3A1488,0x66BF30},
    {0x3A13A8,0x66DA80}
};
inline constexpr unsigned char CameraModes[]{
    0x9A,0xF1,0x5D,0,0xA5,0xF1,0x5D,0,0xB6,0xF1,0x5D,0,0xC7,0xF1,0x5D,0,
    0xF2,0xF1,0x5D,0,0x1D,0xF2,0x5D,0,0x25,0xF2,0x5D,0,0x33,0xF2,0x5D,0
};
inline constexpr unsigned char VisibilityBody[]{
    0x8A,0x81,0x4C,0x10,0,0,0x84,0xC0,0x74,0x29,0x8A,0x44,0x24,8,0x84,
    0xC0,0x75,0x10,0x8B,0x54,0x24,4,0x8B,1,0x52,0xFF,0x90,0xEC,0,0
};
template<class Read,std::size_t N>
bool Bytes(Read& read,GameProfile::Kind kind,DWORD rva,const unsigned char (&expected)[N],Failure* failure) {
    unsigned char actual[N]{};
    const auto mapped=GameAddress::Translate(kind,rva);
    if(!mapped||!read(ImageBase+mapped,actual,sizeof(actual)))return Reject(failure,rva,"anchor_unreadable");
    if(std::memcmp(actual,expected,sizeof(actual)))return Reject(failure,rva,"anchor_bytes_mismatch");
    return true;
}
} // namespace Detail

// Read is an injected read-only memory adapter: bool(address,output,size).
// Each caller must also retain its own native function-prefix validation.
template<class Read>
bool Probe(const GameProfile::Profile& profile,Read read,Failure* failure=nullptr) {
    if(failure)*failure={};
    const auto selected=GameProfile::IdentifyDigest(profile.sha256);
    if(!selected||selected->kind!=profile.kind||selected->timestamp!=profile.timestamp||
        selected->imageSize!=profile.imageSize)return Detail::Reject(failure,0,"unknown_profile");
    IMAGE_DOS_HEADER dos{};
    if(!read(ImageBase,&dos,sizeof(dos)))return Detail::Reject(failure,0,"dos_unreadable");
    if(dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0x40||dos.e_lfanew>0x100000)
        return Detail::Reject(failure,0,"dos_header_mismatch");
    IMAGE_NT_HEADERS32 nt{};
    const DWORD ntRva=static_cast<DWORD>(dos.e_lfanew);
    if(!read(ImageBase+ntRva,&nt,sizeof(nt)))return Detail::Reject(failure,ntRva,"pe_unreadable");
    if(!GameProfile::HeaderMatches(nt,selected))return Detail::Reject(failure,ntRva,"pe_profile_mismatch");
    for(const auto& word:Detail::Words){
        DWORD actual=0;
        const auto mapped=GameAddress::Translate(profile.kind,word.rva);
        const auto target=GameAddress::Translate(profile.kind,word.value-ImageBase);
        if(!mapped||!target||!read(ImageBase+mapped,&actual,sizeof(actual)))return Detail::Reject(failure,word.rva,"anchor_unreadable");
        if(actual!=ImageBase+target)return Detail::Reject(failure,word.rva,"anchor_word_mismatch");
    }
    const auto modes=GameAddress::Translate(profile.kind,0x1DF2A8);
    if(!modes)return Detail::Reject(failure,0x1DF2A8,"camera_table_unmapped");
    for(unsigned i=0;i<sizeof(Detail::CameraModes)/4;++i){
        DWORD old=0,actual=0;std::memcpy(&old,Detail::CameraModes+i*4,4);
        const auto target=GameAddress::Translate(profile.kind,old-ImageBase);
        if(!target||!read(ImageBase+modes+i*4,&actual,4)||actual!=ImageBase+target)
            return Detail::Reject(failure,0x1DF2A8+i*4,"camera_table_mismatch");
    }
    if(!Detail::Bytes(read,profile.kind,0x1EB2CF,Detail::VisibilityBody,failure))return false;
    if(failure)*failure={0,"ready",false};
    return true;
}

// Clock returns an unsigned millisecond tick. Pauses are bounded and the
// subtraction deliberately permits GetTickCount wrapping during startup.
template<class Read,class Clock,class Alive,class Pause>
bool Poll(const GameProfile::Profile& profile,DWORD timeoutMilliseconds,Read read,
          Clock clock,Alive alive,Pause pause,Failure* failure=nullptr) {
    const DWORD started=clock();
    Failure last{};
    for(;;){
        if(!alive()){
            last.reason="process_exited";last.exited=true;
            if(failure)*failure=last;
            return false;
        }
        if(Probe(profile,read,&last)){
            if(failure)*failure=last;
            return true;
        }
        const DWORD elapsed=DWORD(clock()-started);
        if(elapsed>=timeoutMilliseconds){if(failure)*failure=last;return false;}
        const DWORD remaining=timeoutMilliseconds-elapsed;
        pause(remaining<25?remaining:25);
    }
}

// No game code is run, modified, or suspended. The disk identity and loaded
// native layout must both pass before a launcher or DLL installs game hooks.
inline bool ProcessPath(HANDLE process,wchar_t (&path)[32768]) {
    DWORD characters=32768;
    // GetCurrentProcess() is the valid pseudo-handle HANDLE(-1), which is
    // also the spelling of INVALID_HANDLE_VALUE for file APIs.
    return process&&QueryFullProcessImageNameW(process,0,path,&characters);
}
inline bool Wait(HANDLE process,DWORD timeoutMilliseconds=30000) {
    wchar_t path[32768]{};
    char digest[65]{};
    if(!ProcessPath(process,path)||!HashFile(path,digest)){
        std::fprintf(stderr,"Game runtime refused: process EXE identity could not be read (error %lu).\n",GetLastError());
        return false;
    }
    const auto profile=GameProfile::IdentifyDigest(digest);
    if(!profile){
        std::fprintf(stderr,"Game runtime refused: unsupported EXE SHA256 %s.\n",digest);
        return false;
    }
    const auto read=[&](std::uintptr_t address,void* output,std::size_t size){
        SIZE_T copied=0;
        return ReadProcessMemory(process,reinterpret_cast<const void*>(address),output,size,&copied)&&copied==size;
    };
    const auto alive=[&](){DWORD code=0;return GetExitCodeProcess(process,&code)&&code==STILL_ACTIVE;};
    Failure failure{};
    const bool ready=Poll(*profile,timeoutMilliseconds,read,[](){return GetTickCount();},alive,
        [](DWORD milliseconds){Sleep(milliseconds);},&failure);
    if(!ready)std::fprintf(stderr,"Game runtime %s: profile=%s RVA=0x%08lX reason=%s timeout=%lu ms.\n",
        failure.exited?"exited":"not ready",profile->name,failure.rva,failure.reason,timeoutMilliseconds);
    else std::fprintf(stderr,"Game runtime ready: profile=%s; immutable native layout verified.\n",profile->name);
    return ready;
}
} // namespace GameRuntime
