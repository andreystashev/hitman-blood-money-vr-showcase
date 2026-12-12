#pragma once
#include "steam_launch.hpp"
#include "game_runtime.hpp"

// This distribution normally starts a short-lived bootstrap, then a fresh
// process at the SAME game path. Never inject into the exiting bootstrap or
// select a process from another installation by executable name alone.
namespace DirectLaunch {
inline SteamLaunch::Selection Select(const std::vector<SteamLaunch::Candidate>& candidates,
                                    const std::wstring& expected,const FILETIME& started) {
    if(candidates.empty())return {};
    for(const auto& candidate:candidates) {
        if(!candidate.pid||!SteamLaunch::SamePath(candidate.path,expected))
            return {SteamLaunch::State::Rejected,0,"unexpected_game_path"};
        if(CompareFileTime(&candidate.created,&started)<0)
            return {SteamLaunch::State::Rejected,0,"stale_game_process"};
    }
    // A bootstrap and its successor may overlap. Wait for one live process;
    // a persistent ambiguity times out rather than selecting either one.
    if(candidates.size()!=1)return {SteamLaunch::State::Waiting,0,"bootstrap_overlap"};
    return {SteamLaunch::State::Ready,candidates.front().pid,"ready"};
}

inline bool Start(const std::wstring& expected,PROCESS_INFORMATION& game,DWORD timeoutMilliseconds=45000) {
    game={};char digest[65]{};
    if(!HashFile(expected.c_str(),digest))return false;
    const auto profile=GameProfile::IdentifyDigest(digest);
    if(!profile||profile->kind!=GameProfile::Kind::Retail10)return false;
    std::vector<SteamLaunch::Candidate> candidates;
    if(!SteamLaunch::Candidates(candidates)||!candidates.empty()) {
        std::fprintf(stderr,"Direct startup refused: Blood Money is already running or cannot be inspected.\n");return false;
    }
    const auto slash=expected.find_last_of(L'\\');
    if(slash==std::wstring::npos)return false;
    const auto directory=expected.substr(0,slash);
    std::wstring command=L"\""+expected+L"\"";
    FILETIME started{};GetSystemTimeAsFileTime(&started);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION bootstrap{};
    if(!CreateProcessW(expected.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&startup,&bootstrap)) {
        std::fprintf(stderr,"Direct game startup failed (error %lu).\n",GetLastError());return false;
    }
    CloseHandle(bootstrap.hThread);
    const DWORD bootstrapPid=bootstrap.dwProcessId;
    const DWORD begin=GetTickCount();DWORD stablePid=0,stableSince=begin;
    GameRuntime::Failure failure{};
    for(;;) {
        if(!SteamLaunch::Candidates(candidates)) {
            std::fprintf(stderr,"Direct startup refused: cannot inspect game processes.\n");break;
        }
        const auto selected=DirectLaunch::Select(candidates,expected,started);
        if(selected.state==SteamLaunch::State::Rejected) {
            std::fprintf(stderr,"Direct startup refused: %s. No DLLs loaded.\n",selected.reason);break;
        }
        const DWORD now=GetTickCount();
        if(selected.state!=SteamLaunch::State::Ready){stablePid=0;stableSince=now;}
        else {
            if(stablePid!=selected.pid){stablePid=selected.pid;stableSince=now;}
            // Let the ordinary bootstrap handoff finish. This is a bounded
            // stability check, not a bypass of the native-layout gate below.
            if(DWORD(now-stableSince)>=200) {
                HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|
                    PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,selected.pid);
                if(process) {
                    const auto read=[&](std::uintptr_t address,void* output,std::size_t size){
                        SIZE_T copied=0;return ReadProcessMemory(process,reinterpret_cast<const void*>(address),output,size,&copied)&&copied==size;
                    };
                    if(SteamLaunch::ProcessMatches(process,expected,&started)&&GameRuntime::Probe(*profile,read,&failure)&&
                       SteamLaunch::ProcessMatches(process,expected,&started)) {
                        CloseHandle(bootstrap.hProcess);
                        game.hProcess=process;game.dwProcessId=selected.pid;
                        std::fprintf(stderr,"Direct game selected: bootstrap PID %lu, game PID %lu; exact path, fresh creation time and native layout verified.\n",bootstrapPid,selected.pid);
                        return true;
                    }
                    CloseHandle(process);
                }
            }
        }
        const DWORD elapsed=DWORD(GetTickCount()-begin);
        if(elapsed>=timeoutMilliseconds) {
            std::fprintf(stderr,"Direct startup timed out: native RVA 0x%08lX, reason=%s. No DLLs loaded.\n",failure.rva,failure.reason);break;
        }
        const DWORD remaining=timeoutMilliseconds-elapsed;Sleep(remaining<25?remaining:25);
    }
    CloseHandle(bootstrap.hProcess);return false;
}
} // namespace DirectLaunch
