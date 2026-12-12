#pragma once
#include "launcher_vr_start.hpp"
#include <cassert>
#include <vector>

// Inject every side effect and the clock: no Steam/VR process or real wait.
namespace LauncherVRStartTests {
inline void Run(){
    using LauncherVRCheck::Result;using LauncherVRCheck::State;
    struct Scenario {
        std::vector<Result> results;unsigned reads=0,starts=0,pauses=0,progress=0;
        DWORD now=0,waited=0;LauncherVRStart::StartResult start{true,0};
        Result Run(DWORD timeoutMs=20000){
            return LauncherVRStart::PrepareSteamVR(L"C:\\VR mod\\",[&](const std::wstring& folder){
                assert(folder==L"C:\\VR mod\\");assert(!results.empty());
                const auto index=reads<results.size()?reads:results.size()-1;++reads;return results[index];
            },[&]{++starts;return start;},[&]{return now;},[&](DWORD milliseconds){
                assert(milliseconds>0&&milliseconds<=100);++pauses;now+=milliseconds;waited+=milliseconds;
            },[&]{++progress;},timeoutMs);
        }
    };
    Scenario absent;absent.results={{State::NotRunning},{State::CompositorMissing},{State::Ready}};
    assert(absent.Run().Ready()&&absent.starts==1&&absent.reads==3&&absent.progress>0);
    Scenario existing;existing.results={{State::Ready}};
    assert(existing.Run().Ready()&&existing.starts==0&&existing.pauses==0);
    Scenario waiting;waiting.results={{State::NotRunning},{State::CompositorMissing}};
    auto result=waiting.Run(350);assert(!result.Ready()&&result.state==State::CompositorMissing);
    assert(waiting.starts==1&&waiting.waited==350&&waiting.now==350);
    Scenario failed;failed.results={{State::CompositorMissing}};failed.start={false,ERROR_ACCESS_DENIED};
    result=failed.Run();assert(result.state==State::CompositorMissing&&result.systemError==ERROR_ACCESS_DENIED&&failed.starts==1&&failed.pauses==0);
    Scenario standby;standby.results={{State::Standby},{State::PoseUnavailable},{State::HeadsetDisconnected},{State::Ready}};
    assert(standby.Run().Ready()&&standby.starts==0&&standby.reads==4);
    Scenario transient;transient.results={{State::CompositorMissing},{State::InitializationFailed,0,vr::VRInitError_Driver_WirelessHmdNotConnected},{State::Ready}};
    assert(transient.Run().Ready()&&transient.starts==1);
    Scenario broken;broken.results={{State::NotRunning},{State::LoaderUnavailable,ERROR_BAD_EXE_FORMAT}};
    result=broken.Run();assert(result.state==State::LoaderUnavailable&&broken.starts==1&&broken.reads==2);
    Scenario noRestart;noRestart.results={{State::Standby},{State::NotRunning},{State::CompositorMissing}};
    assert(!noRestart.Run(250).Ready()&&noRestart.starts==0);
    Scenario wrapped;wrapped.now=MAXDWORD-50;wrapped.results={{State::NotRunning},{State::CompositorMissing}};
    result=wrapped.Run(250);assert(!result.Ready()&&wrapped.starts==1&&wrapped.waited==250&&wrapped.now==199);
    Scenario noWait;noWait.results={{State::NotRunning}};
    assert(!noWait.Run(0).Ready()&&noWait.starts==0&&noWait.pauses==0);
}
} // namespace LauncherVRStartTests
