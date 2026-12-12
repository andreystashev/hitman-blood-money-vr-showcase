#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <cstdint>
#include <string>
#include "../vendor/openvr.h"

// Inspect an existing SteamVR connection. Never start a runtime to manufacture
// a successful check: Steam Link's desktop stream alone is not a VR session.
namespace LauncherVRCheck {
enum class State : unsigned {
    Ready=0,InspectionFailed=1,NotRunning=2,CompositorMissing=3,LoaderUnavailable=4,
    InitializationFailed=5,InterfaceUnavailable=6,HeadsetDisconnected=7,PoseUnavailable=8,Standby=9
};
struct Result {
    State state=State::InspectionFailed;
    DWORD systemError=0;
    int runtimeError=0;
    bool Ready()const{return state==State::Ready;}
};
struct ProcessSnapshot {
    bool inspected=false,server=false,compositor=false;
    DWORD error=0;
};
struct RuntimeSnapshot {
    Result access{State::InitializationFailed};
    bool connected=false,poseValid=false;
    vr::EDeviceActivityLevel activity=vr::k_EDeviceActivityLevel_Unknown;
};
using ProcessReader=ProcessSnapshot(*)();
using RuntimeReader=RuntimeSnapshot(*)(const std::wstring&);

inline const char* Name(State state){
    switch(state){
        case State::Ready:return "ready";
        case State::InspectionFailed:return "inspection_failed";
        case State::NotRunning:return "steamvr_not_running";
        case State::CompositorMissing:return "compositor_missing";
        case State::LoaderUnavailable:return "loader_unavailable";
        case State::InitializationFailed:return "initialization_failed";
        case State::InterfaceUnavailable:return "interface_unavailable";
        case State::HeadsetDisconnected:return "headset_disconnected";
        case State::PoseUnavailable:return "pose_unavailable";
        case State::Standby:return "headset_standby";
    }return "unknown";
}
inline int ExitCode(const Result& result){return result.Ready()?0:40+static_cast<int>(result.state);}
inline bool DecodeExitCode(DWORD code,Result& result){
    if(code==0){result={State::Ready};return true;}
    if(code<41||code>49)return false;
    result={static_cast<State>(code-40)};return true;
}
inline std::wstring Message(const Result& result){
    std::wstring message;
    switch(result.state){
        case State::Ready:return L"The headset is connected to SteamVR and tracking is ready.";
        case State::InspectionFailed:message=L"Could not inspect the SteamVR processes. Retry the connection check.";break;
        case State::NotRunning:message=L"SteamVR is not running. Connect the headset to SteamVR through your VR application first.";break;
        case State::CompositorMissing:message=L"SteamVR is not ready to display an image in the headset yet.";break;
        case State::LoaderUnavailable:message=L"Could not load the packaged openvr_api.dll from the mod folder. Check that the mod installation is complete.";break;
        case State::InitializationFailed:message=L"Could not connect to the running SteamVR runtime. Check the headset VR connection and retry.";break;
        case State::InterfaceUnavailable:message=L"SteamVR did not provide its headset tracking interface. Check the connection and retry.";break;
        case State::HeadsetDisconnected:message=L"SteamVR is running, but no VR headset is connected to it.";break;
        case State::PoseUnavailable:message=L"The headset is connected to SteamVR, but tracking is not ready. Put on the headset and retry.";break;
        case State::Standby:message=L"The SteamVR headset is in standby. Put it on and restore the VR connection.";break;
    }
    if(result.systemError)message+=(L"\nWindows error: ")+std::to_wstring(result.systemError)+L".";
    if(result.runtimeError)message+=(L"\nSteamVR error: ")+std::to_wstring(result.runtimeError)+L".";
    if(result.state==State::NotRunning||result.state==State::CompositorMissing||result.state==State::InitializationFailed||
       result.state==State::HeadsetDisconnected||result.state==State::Standby)
        message+=L"\n\nOn Quest, open Steam Link and start a VR connection to this PC. A desktop stream alone is not enough. Retry the mod after connecting.";
    if(result.state==State::NotRunning)message+=L"\n\nWhen you play, the mod launcher will start SteamVR and wait for the headset connection.";
    return message;
}

namespace Detail {
inline ProcessSnapshot Processes(){
    ProcessSnapshot result;
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE){result.error=GetLastError();return result;}
    PROCESSENTRY32W process{};process.dwSize=sizeof(process);
    if(Process32FirstW(snapshot,&process)){
        do{
            result.server|=!_wcsicmp(process.szExeFile,L"vrserver.exe");
            result.compositor|=!_wcsicmp(process.szExeFile,L"vrcompositor.exe");
        }while(Process32NextW(snapshot,&process));
        result.error=GetLastError();
    }else result.error=GetLastError();
    CloseHandle(snapshot);
    result.inspected=result.error==ERROR_NO_MORE_FILES;
    if(result.inspected)result.error=0;
    return result;
}
struct RuntimeModule {
    using Init=std::uint32_t(VR_CALLTYPE*)(vr::EVRInitError*,vr::EVRApplicationType,const char*);
    using Interface=void*(VR_CALLTYPE*)(const char*,vr::EVRInitError*);
    using Shutdown=void(VR_CALLTYPE*)();
    HMODULE module=nullptr;Shutdown shutdown=nullptr;bool attempted=false;
    RuntimeModule()=default;
    RuntimeModule(const RuntimeModule&)=delete;
    RuntimeModule& operator=(const RuntimeModule&)=delete;
    ~RuntimeModule(){if(attempted&&shutdown)shutdown();if(module)FreeLibrary(module);}
};
inline RuntimeSnapshot Runtime(const std::wstring& folder){
    RuntimeSnapshot result;RuntimeModule api;
    auto library=folder;if(!library.empty()&&library.back()!=L'\\'&&library.back()!=L'/')library+=L'\\';
    library+=L"openvr_api.dll";
    api.module=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!api.module){result.access={State::LoaderUnavailable,GetLastError()};return result;}
    const auto initialize=reinterpret_cast<RuntimeModule::Init>(GetProcAddress(api.module,"VR_InitInternal2"));
    const auto getInterface=reinterpret_cast<RuntimeModule::Interface>(GetProcAddress(api.module,"VR_GetGenericInterface"));
    api.shutdown=reinterpret_cast<RuntimeModule::Shutdown>(GetProcAddress(api.module,"VR_ShutdownInternal"));
    if(!initialize||!getInterface||!api.shutdown){result.access={State::LoaderUnavailable,ERROR_PROC_NOT_FOUND};return result;}
    vr::EVRInitError error=vr::VRInitError_None;api.attempted=true;
    initialize(&error,vr::VRApplication_Background,nullptr);
    if(error!=vr::VRInitError_None){result.access={State::InitializationFailed,0,static_cast<int>(error)};return result;}
    auto* system=static_cast<vr::IVRSystem*>(getInterface(vr::IVRSystem_Version,&error));
    if(!system||error!=vr::VRInitError_None){result.access={State::InterfaceUnavailable,0,static_cast<int>(error)};return result;}
    error=system->SetSDKVersion(vr::k_nSteamVRVersionMajor,vr::k_nSteamVRVersionMinor,vr::k_nSteamVRVersionBuild);
    if(error!=vr::VRInitError_None){result.access={State::InterfaceUnavailable,0,static_cast<int>(error)};return result;}
    vr::TrackedDevicePose_t pose{};
    system->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding,0,&pose,1);
    result.connected=pose.bDeviceIsConnected&&system->IsTrackedDeviceConnected(vr::k_unTrackedDeviceIndex_Hmd);
    result.poseValid=pose.bPoseIsValid;
    result.activity=system->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd);
    result.access={State::Ready};return result;
}
} // namespace Detail

inline Result CheckSteamVR(const std::wstring& folder,ProcessReader processes=Detail::Processes,RuntimeReader runtime=Detail::Runtime){
    if(!processes)return {State::InspectionFailed,ERROR_INVALID_PARAMETER};
    const auto live=processes();
    if(!live.inspected)return {State::InspectionFailed,live.error};
    if(!live.server)return {State::NotRunning};
    if(!live.compositor)return {State::CompositorMissing};
    // This gate precedes even loading the OpenVR DLL. A background init must
    // not turn a Steam Link desktop connection into a waiting standalone server.
    if(!runtime)return {State::InitializationFailed,ERROR_INVALID_PARAMETER};
    const auto hmd=runtime(folder);if(!hmd.access.Ready())return hmd.access;
    if(!hmd.connected)return {State::HeadsetDisconnected};
    if(!hmd.poseValid)return {State::PoseUnavailable};
    if(hmd.activity==vr::k_EDeviceActivityLevel_Standby)return {State::Standby};
    return {State::Ready};
}
} // namespace LauncherVRCheck
