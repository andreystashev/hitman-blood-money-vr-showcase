#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include "hands_ipc.hpp"
#define OVR_CAPI_NO_UTILS
#include <OVR_CAPI.h>

namespace {
using ModeFunction = void (*)(int);

bool Snapshot(HandsIPC::SharedTracking* shared, HandsIPC::SharedTracking& copy) {
    for (int attempt = 0; attempt < 10; ++attempt) {
        const LONG before = InterlockedCompareExchange(&shared->sequence, 0, 0);
        if (before & 1) continue;
        std::memcpy(&copy, shared, sizeof(copy));
        MemoryBarrier();
        if (before == InterlockedCompareExchange(&shared->sequence, 0, 0)) return true;
    }
    return false;
}

bool WaitFrame(HandsIPC::SharedTracking* shared, decltype(&ovr_GetSessionStatus) status,
        ModeFunction setMode, int mode, HandsIPC::SharedTracking& frame) {
    setMode(mode);
    for (DWORD start = GetTickCount(); GetTickCount() - start < 3000;) {
        InterlockedExchange(&shared->consumerHeartbeatTick, static_cast<LONG>(GetTickCount()));
        struct StatusStorage { ovrSessionStatus value; unsigned char extra[64]; } current{};
        const auto result = status(reinterpret_cast<ovrSession>(static_cast<ULONG_PTR>(0x47)), &current.value);
        if (result != ovrSuccess || !current.value.HmdPresent) return false;
        if (Snapshot(shared, frame) && frame.hostPid == static_cast<LONG>(GetCurrentProcessId()) &&
            frame.connected && frame.sequence) {
            if ((mode == 0 && !frame.error) || (mode == 1 && frame.error == -91205) ||
                (mode == 2 && !frame.error && !frame.frame.hands[0].pose.orientationValid) ||
                (mode == 3 && frame.error == -91207) || (mode == 4 && frame.error == -91204) ||
                (mode == 5 && frame.error == -91210) || (mode == 6 && frame.error == -91204)) return true;
        }
        Sleep(10);
    }
    return false;
}
}

int wmain(int argc, wchar_t** argv) {
    const DWORD fixtureConsumerPid = argc == 5 ? std::wcstoul(argv[4], nullptr, 10) : 0;
    if (argc != 5 || std::wcscmp(argv[3], L"--pid") || !fixtureConsumerPid) {
        std::fputs("Usage: hands_relay_test.exe FAKE_RUNTIME_PATH RELAY_DLL_PATH --pid ALIVE_PARENT_PID\n", stderr);
        return 64;
    }
    HMODULE runtime = LoadLibraryW(argv[1]);
    if (!runtime) return 1;
    const auto status = reinterpret_cast<decltype(&ovr_GetSessionStatus)>(GetProcAddress(runtime, "ovr_GetSessionStatus"));
    const auto setMode = reinterpret_cast<ModeFunction>(GetProcAddress(runtime, "FixtureMode"));
    if (!status || !setMode) return 2;
    wchar_t name[96]{};
    if (!HandsIPC::ActiveMappingName(fixtureConsumerPid, name, sizeof(name) / sizeof(name[0]))) return 3;
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        sizeof(HandsIPC::SharedTracking), name);
    if (!mapping || GetLastError() == ERROR_ALREADY_EXISTS) return 3;
    auto* shared = static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS,
        0, 0, sizeof(HandsIPC::SharedTracking)));
    if (!shared) return 3;
    shared->magic = HandsIPC::Magic; shared->version = HandsIPC::Version;
    shared->bytes = sizeof(*shared); shared->gamePid = fixtureConsumerPid;
    shared->consumerHeartbeatTick = static_cast<LONG>(GetTickCount());
    if (!LoadLibraryW(argv[2])) return 4;
    HandsIPC::SharedTracking frame{};
    if (!WaitFrame(shared, status, setMode, 0, frame)) return 5;
    if (!frame.frame.head.orientationValid || !frame.frame.hands[0].pose.positionValid ||
        !frame.frame.hands[1].pose.positionValid || !frame.frame.hands[0].inputValid ||
        !frame.frame.hands[1].inputValid || frame.frame.hands[0].trigger != .75f ||
        !std::strstr(frame.errorText, "source=compositor visible=1") ||
        !std::strstr(frame.errorText, "controllers=0x00000003")) return 6;
    for (int mode = 1; mode <= 6; ++mode) {
        if (!WaitFrame(shared, status, setMode, mode, frame)) return 10 + mode;
        if (mode == 1 && (frame.frame.hands[0].pose.orientationValid ||
                         frame.frame.hands[1].pose.orientationValid)) return 21;
        if (mode == 2 && (frame.frame.hands[0].inputValid ||
                         !frame.frame.hands[1].inputValid)) return 22;
        if (mode == 3 && (frame.frame.hands[0].inputValid || frame.frame.hands[0].trigger ||
                         frame.frame.hands[1].inputValid || frame.frame.hands[1].trigger ||
                         !std::strstr(frame.errorText, "inputL=1002 inputR=1002"))) return 23;
        if (mode >= 4 && (frame.frame.head.orientationValid || frame.frame.hands[0].pose.positionValid ||
                          frame.frame.hands[1].pose.positionValid || frame.frame.hands[0].trigger ||
                          frame.frame.hands[1].trigger)) return 20 + mode;
    }
    InterlockedExchange(&shared->shutdown, 1);
    bool stopped = false;
    for (DWORD start = GetTickCount(); GetTickCount() - start < 2000;) {
        if (!InterlockedCompareExchange(&shared->hostPid, 0, 0)) { stopped = true; break; }
        Sleep(10);
    }
    if (!stopped || !Snapshot(shared, frame) || frame.connected ||
        frame.frame.hands[0].pose.orientationValid || frame.frame.hands[1].pose.orientationValid) return 30;
    std::puts("Active compositor relay fixture passed: live poses/inputs, one/both lost hands, unavailable input, visibility/mount/display loss, shutdown.");
    // The DLL owns a forwarding trampoline for this process lifetime. Do not
    // unload it or its pinned fake runtime while that callback can be entered.
    return 0;
}
