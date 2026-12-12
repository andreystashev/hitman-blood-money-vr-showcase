#pragma once
#include "launcher_vr_check.hpp"
#include <cassert>

// Snapshot fixtures only: these checks never load a DLL or contact SteamVR.
namespace LauncherVRCheckTests {
struct Fixture {
    inline static LauncherVRCheck::ProcessSnapshot processes{};
    inline static LauncherVRCheck::RuntimeSnapshot runtime{};
    inline static unsigned reads=0;
    inline static std::wstring requestedFolder;
    static LauncherVRCheck::ProcessSnapshot Processes(){return processes;}
    static LauncherVRCheck::RuntimeSnapshot Runtime(const std::wstring& folder){++reads;requestedFolder=folder;return runtime;}
};
inline void Run(){
    using namespace LauncherVRCheck;
    const std::wstring folder=L"C:\\VR mod\\";
    const auto check=[&](){return CheckSteamVR(folder,Fixture::Processes,Fixture::Runtime);};
    Fixture::reads=0;Fixture::processes={false,false,false,ERROR_ACCESS_DENIED};
    auto result=check();assert(result.state==State::InspectionFailed&&result.systemError==ERROR_ACCESS_DENIED&&Fixture::reads==0);
    Fixture::processes={true,false,false};assert(check().state==State::NotRunning&&Fixture::reads==0);
    // A failed standalone server without a compositor must not invoke runtime
    // initialization, even if the fixture would otherwise report a live HMD.
    Fixture::runtime.access={State::Ready};Fixture::runtime.connected=Fixture::runtime.poseValid=true;
    Fixture::runtime.activity=vr::k_EDeviceActivityLevel_UserInteraction;
    Fixture::processes={true,true,false};assert(check().state==State::CompositorMissing&&Fixture::reads==0);
    Fixture::processes={true,false,true};assert(check().state==State::NotRunning&&Fixture::reads==0);
    Fixture::processes={true,true,true};result=check();
    assert(result.Ready()&&Fixture::reads==1&&Fixture::requestedFolder==folder);
    // A stale vrlink HMD can retain a connected, valid pose while in standby.
    Fixture::runtime.activity=vr::k_EDeviceActivityLevel_Standby;assert(check().state==State::Standby);
    Fixture::runtime.activity=vr::k_EDeviceActivityLevel_Idle;assert(check().Ready());
    Fixture::runtime.connected=false;assert(check().state==State::HeadsetDisconnected);
    Fixture::runtime.connected=true;Fixture::runtime.poseValid=false;assert(check().state==State::PoseUnavailable);
    Fixture::runtime.poseValid=true;Fixture::runtime.access={State::LoaderUnavailable,ERROR_BAD_EXE_FORMAT};
    result=check();assert(result.state==State::LoaderUnavailable&&result.systemError==ERROR_BAD_EXE_FORMAT);
    Fixture::runtime.access={State::InitializationFailed,0,vr::VRInitError_Driver_WirelessHmdNotConnected};
    result=check();assert(result.state==State::InitializationFailed&&result.runtimeError==215);
    Fixture::runtime.access={State::InterfaceUnavailable,0,vr::VRInitError_Init_InterfaceNotFound};
    assert(check().state==State::InterfaceUnavailable);
    assert(CheckSteamVR(folder,nullptr,Fixture::Runtime).state==State::InspectionFailed);
    assert(CheckSteamVR(folder,Fixture::Processes,nullptr).state==State::InitializationFailed);
    for(const auto state:{State::Ready,State::InspectionFailed,State::NotRunning,State::CompositorMissing,State::LoaderUnavailable,
        State::InitializationFailed,State::InterfaceUnavailable,State::HeadsetDisconnected,State::PoseUnavailable,State::Standby}){
        Result original{state},decoded;const int code=ExitCode(original);
        assert(DecodeExitCode(static_cast<DWORD>(code),decoded)&&decoded.state==state);
        assert(!Message(original).empty());
    }
    Result unchanged{State::Standby};assert(!DecodeExitCode(40,unchanged)&&unchanged.state==State::Standby);
    assert(!DecodeExitCode(50,unchanged)&&!DecodeExitCode(MAXDWORD,unchanged));
    assert(ExitCode({State::CompositorMissing})==43&&ExitCode({State::Standby})==49);
    assert(Message({State::CompositorMissing}).find(L"desktop stream")!=std::wstring::npos);
    assert(Message({State::InitializationFailed,0,215}).find(L"215")!=std::wstring::npos);
}
} // namespace LauncherVRCheckTests
