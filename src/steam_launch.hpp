#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include "profile.hpp"

namespace SteamLaunch {
inline std::wstring NormalizePath(std::wstring path) {
    for(auto& c:path)if(c==L'/')c=L'\\';
    if(path.compare(0,4,L"\\\\?\\")==0)path.erase(0,4);
    return path;
}
inline bool SamePath(const std::wstring& first,const std::wstring& second) {
    return _wcsicmp(NormalizePath(first).c_str(),NormalizePath(second).c_str())==0;
}
struct Candidate {
    DWORD pid=0;
    std::wstring path;
    FILETIME created{};
};
enum class State { Waiting,Ready,Rejected };
struct Selection {
    State state=State::Waiting;
    DWORD pid=0;
    const char* reason="not_started";
};
// The caller supplies only live processes named HitmanBloodMoney.exe. Refuse
// ambiguity and other installations instead of guessing a Steam child PID.
inline Selection Select(const std::vector<Candidate>& candidates,const std::wstring& expected,const FILETIME& started) {
    if(candidates.empty())return {};
    DWORD pid=0;
    for(const auto& candidate:candidates) {
        if(!candidate.pid||!SamePath(candidate.path,expected))return {State::Rejected,0,"unexpected_game_path"};
        if(CompareFileTime(&candidate.created,&started)<0)return {State::Rejected,0,"stale_game_process"};
        if(pid)return {State::Rejected,0,"ambiguous_game_processes"};
        pid=candidate.pid;
    }
    return {State::Ready,pid,"ready"};
}
inline bool Candidates(std::vector<Candidate>& result) {
    result.clear();
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return false;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    bool success=Process32FirstW(snapshot,&entry)!=FALSE;
    if(success)do {
        if(_wcsicmp(entry.szExeFile,L"HitmanBloodMoney.exe"))continue;
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ProcessID);
        // A bootstrap may exit after the process snapshot was taken. Only a
        // vanished PID is benign; access denied to a live process still fails.
        if(!process){if(GetLastError()==ERROR_INVALID_PARAMETER)continue;success=false;break;}
        const DWORD alive=WaitForSingleObject(process,0);
        if(alive==WAIT_OBJECT_0){CloseHandle(process);continue;}
        wchar_t path[32768]{};DWORD characters=32768;FILETIME created{},exited{},kernel{},user{};
        success=alive==WAIT_TIMEOUT&&QueryFullProcessImageNameW(process,0,path,&characters)&&
            GetProcessTimes(process,&created,&exited,&kernel,&user);
        if(!success&&WaitForSingleObject(process,0)==WAIT_OBJECT_0){CloseHandle(process);success=true;continue;}
        CloseHandle(process);
        if(!success)break;
        result.push_back({entry.th32ProcessID,path,created});
    }while(Process32NextW(snapshot,&entry));
    if(success)success=GetLastError()==ERROR_NO_MORE_FILES;
    const DWORD error=GetLastError();CloseHandle(snapshot);SetLastError(error);
    return success;
}
inline bool ProcessMatches(HANDLE process,const std::wstring& expected,const FILETIME* createdAfter=nullptr) {
    wchar_t path[32768]{};DWORD characters=32768;
    if(!QueryFullProcessImageNameW(process,0,path,&characters)||!SamePath(path,expected))return false;
    if(createdAfter) {
        FILETIME created{},exited{},kernel{},user{};
        if(!GetProcessTimes(process,&created,&exited,&kernel,&user)||CompareFileTime(&created,createdAfter)<0)return false;
    }
    return WaitForSingleObject(process,0)==WAIT_TIMEOUT;
}
inline bool ClientPath(std::wstring& path) {
    wchar_t value[32768]{};DWORD bytes=sizeof(value);
    const LONG error=RegGetValueW(HKEY_CURRENT_USER,L"Software\\Valve\\Steam",L"SteamExe",RRF_RT_REG_SZ,
        nullptr,value,&bytes);
    if(error!=ERROR_SUCCESS||bytes<sizeof(wchar_t)||!value[0]||wcschr(value,L'\"')) {
        std::fprintf(stderr,"Cannot read the installed Steam client from HKCU Software\\Valve\\Steam SteamExe (error %ld).\n",error);
        return false;
    }
    path=NormalizePath(value);
    const DWORD attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_DIRECTORY)) {
        std::fprintf(stderr,"The Steam client registered for this Windows user is missing.\n");return false;
    }
    return true;
}
// Normal Steam startup only: no Steam environment overrides, process patches,
// suspended unpacker, files in the game folder, or PID handoff assumptions.
inline bool Start(const std::wstring& expected,PROCESS_INFORMATION& game,DWORD timeoutMilliseconds=60000) {
    game={};char digest[65]{};
    if(!HashFile(expected.c_str(),digest))return false;
    const auto profile=GameProfile::IdentifyDigest(digest);
    if(!profile||profile->kind!=GameProfile::Kind::SteamPacked) {
        std::fprintf(stderr,"Steam startup refused: the requested EXE is not a known Steam distribution.\n");return false;
    }
    std::vector<Candidate> candidates;
    if(!Candidates(candidates)||!candidates.empty()) {
        std::fprintf(stderr,"Steam startup refused: Blood Money is already running or its processes cannot be inspected.\n");return false;
    }
    std::wstring client;
    if(!ClientPath(client))return false;
    const auto slash=client.find_last_of(L'\\');
    if(slash==std::wstring::npos)return false;
    const auto directory=client.substr(0,slash);
    std::wstring command=L"\""+client+L"\" -applaunch 6860";
    FILETIME started{};GetSystemTimeAsFileTime(&started);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION helper{};
    if(!CreateProcessW(client.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,directory.c_str(),&startup,&helper)) {
        std::fprintf(stderr,"Steam client startup failed (error %lu).\n",GetLastError());return false;
    }
    CloseHandle(helper.hThread);CloseHandle(helper.hProcess);
    std::fprintf(stderr,"Steam AppID 6860 requested; waiting up to %lu seconds for the requested game path.\n",timeoutMilliseconds/1000);
    const DWORD begin=GetTickCount();DWORD nextProgress=5000;
    for(;;) {
        if(!Candidates(candidates)) {
            std::fprintf(stderr,"Steam startup refused: cannot inspect game processes (error %lu).\n",GetLastError());return false;
        }
        const auto selected=Select(candidates,expected,started);
        if(selected.state==State::Rejected) {
            std::fprintf(stderr,"Steam startup refused: %s. No DLLs loaded.\n",selected.reason);return false;
        }
        if(selected.state==State::Ready) {
            HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|
                PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,selected.pid);
            if(!process||!ProcessMatches(process,expected,&started)) {
                if(process)CloseHandle(process);
                std::fprintf(stderr,"Steam game selection changed before attachment. No DLLs loaded.\n");return false;
            }
            game.hProcess=process;game.dwProcessId=selected.pid;
            std::fprintf(stderr,"Steam game selected: PID %lu; exact path and fresh creation time verified.\n",selected.pid);
            return true;
        }
        const DWORD elapsed=DWORD(GetTickCount()-begin);
        if(elapsed>=timeoutMilliseconds) {
            std::fprintf(stderr,"Steam startup timed out after %lu seconds. Check Steam first-run prompts and start the game manually before using --attach PID.\n",timeoutMilliseconds/1000);
            return false;
        }
        if(elapsed>=nextProgress) {
            std::fprintf(stderr,"Waiting for Steam to start Blood Money (%lu seconds)...\n",elapsed/1000);
            nextProgress=elapsed+5000;
        }
        const DWORD remaining=timeoutMilliseconds-elapsed;Sleep(remaining<50?remaining:50);
    }
}
} // namespace SteamLaunch
