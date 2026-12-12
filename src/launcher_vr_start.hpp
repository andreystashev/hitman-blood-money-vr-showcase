#pragma once
#include "launcher_vr_check.hpp"
#include "steam_launch.hpp"

// Play may request SteamVR through Steam, then wait for the same real headset
// check as the read-only Check button. Starting a process never proves readiness.
namespace LauncherVRStart {
struct StartResult {bool started=false;DWORD error=0;};
inline StartResult StartSteamVR(){
    std::wstring client;if(!SteamLaunch::ClientPath(client))return {false,ERROR_FILE_NOT_FOUND};
    const auto separator=client.find_last_of(L'\\');
    if(separator==std::wstring::npos)return {false,ERROR_BAD_PATHNAME};
    const auto directory=client.substr(0,separator);
    auto command=L"\""+client+L"\" -applaunch 250820";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(client.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,directory.c_str(),&startup,&process))
        return {false,GetLastError()};
    CloseHandle(process.hThread);CloseHandle(process.hProcess);return {true,0};
}
inline bool Recoverable(const LauncherVRCheck::Result& result){
    using State=LauncherVRCheck::State;
    switch(result.state){
        case State::NotRunning:case State::CompositorMissing:case State::HeadsetDisconnected:
        case State::PoseUnavailable:case State::Standby:return true;
        case State::InitializationFailed:
            switch(result.runtimeError){
                case vr::VRInitError_Init_HmdNotFound:case vr::VRInitError_Init_Retry:
                case vr::VRInitError_Init_AnotherAppLaunching:case vr::VRInitError_Init_ShuttingDown:
                case vr::VRInitError_Init_NoServerForBackgroundApp:case vr::VRInitError_Init_HmdNotFoundPresenceFailed:
                case vr::VRInitError_Driver_WirelessHmdNotConnected:return true;
                default:return false;
            }
        default:return false;
    }
}

template<class Check,class Start,class Clock,class Pause,class Progress>
LauncherVRCheck::Result PrepareSteamVR(const std::wstring& folder,Check check,Start start,Clock clock,Pause pause,
                                      Progress progress,DWORD timeoutMs=20000){
    const DWORD began=clock();progress();auto result=check(folder);
    if(result.Ready()||!Recoverable(result))return result;
    if(DWORD(clock()-began)>=timeoutMs)return result;
    const bool request=result.state==LauncherVRCheck::State::NotRunning||result.state==LauncherVRCheck::State::CompositorMissing;
    if(request){
        progress();const auto started=start();
        if(!started.started){result.systemError=started.error?started.error:ERROR_GEN_FAILURE;return result;}
    }
    for(;;){
        progress();const DWORD elapsed=DWORD(clock()-began);
        if(elapsed>=timeoutMs)return result;
        const DWORD remaining=timeoutMs-elapsed;pause(remaining<100?remaining:100);
        result=check(folder);
        if(result.Ready()||!Recoverable(result))return result;
    }
}
inline LauncherVRCheck::Result PrepareSteamVR(const std::wstring& folder,DWORD timeoutMs=20000,void(*progress)()=nullptr){
    return PrepareSteamVR(folder,[](const std::wstring& path){return LauncherVRCheck::CheckSteamVR(path);},
        []{return StartSteamVR();},[]{return GetTickCount();},[](DWORD milliseconds){Sleep(milliseconds);},
        [progress]{if(progress)progress();},timeoutMs);
}
} // namespace LauncherVRStart
