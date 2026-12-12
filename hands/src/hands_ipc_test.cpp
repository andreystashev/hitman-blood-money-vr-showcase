#include "hands_ipc.hpp"
#include <cstdio>
#include <cstring>
#include <string>

namespace {

int failures = 0;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

class Mapping {
public:
    HANDLE handle = nullptr;
    HandsIPC::SharedTracking* shared = nullptr;

    ~Mapping() {
        if (shared) UnmapViewOfFile(shared);
        if (handle) CloseHandle(handle);
    }

    bool Create() {
        wchar_t name[80];
        if (!HandsIPC::MappingName(GetCurrentProcessId(), name, sizeof(name) / sizeof(name[0]))) return false;
        handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                    sizeof(HandsIPC::SharedTracking), name);
        const DWORD error = GetLastError();
        // Never take over another caller's existing mapping.
        if (!handle || error == ERROR_ALREADY_EXISTS) return false;
        shared = static_cast<HandsIPC::SharedTracking*>(
            MapViewOfFile(handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HandsIPC::SharedTracking)));
        return shared != nullptr;
    }

    void Reset() {
        std::memset(static_cast<void*>(shared), 0, sizeof(*shared));
        shared->magic = HandsIPC::Magic;
        shared->version = HandsIPC::Version;
        shared->bytes = sizeof(*shared);
        shared->gamePid = GetCurrentProcessId();
        InterlockedExchange(&shared->consumerHeartbeatTick, static_cast<LONG>(GetTickCount()));
    }
};

bool RunHost(const wchar_t* executable, DWORD expectedExit, const char* name) {
    std::wstring command = L"\"";
    command += executable;
    command += L"\" --serve ";
    command += std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child)) {
        std::fprintf(stderr, "FAIL: %s: CreateProcess failed (%lu).\n", name, GetLastError());
        ++failures;
        return false;
    }
    CloseHandle(child.hThread);
    const DWORD wait = WaitForSingleObject(child.hProcess, 4000);
    if (wait != WAIT_OBJECT_0) {
        std::fprintf(stderr, "FAIL: %s: host did not exit before 4 seconds.\n", name);
        ++failures;
        // This is the test's own child; no game or existing process is touched.
        TerminateProcess(child.hProcess, 75);
        WaitForSingleObject(child.hProcess, 1000);
        CloseHandle(child.hProcess);
        return false;
    }
    DWORD exitCode = STILL_ACTIVE;
    const bool read = GetExitCodeProcess(child.hProcess, &exitCode) != FALSE;
    CloseHandle(child.hProcess);
    if (!read || exitCode != expectedExit) {
        std::fprintf(stderr, "FAIL: %s: expected exit %lu, observed %lu.\n", name, expectedExit, exitCode);
        ++failures;
        return false;
    }
    return true;
}

void SeedFrame(HandsIPC::SharedTracking& shared) {
    shared.sequence = 246;
    shared.connected = 1;
    shared.error = 123;
    shared.heartbeatTick = 456;
    std::snprintf(shared.errorText, sizeof(shared.errorText), "Sentinel payload must be preserved or explicitly cleared.");
    shared.frame.present = true;
    shared.frame.mounted = true;
    shared.frame.tick = 10;
    shared.frame.head.orientationValid = true;
    shared.frame.head.positionValid = true;
    shared.frame.head.position[0] = 2;
    shared.frame.head.rotation[0] = 1;
    shared.frame.head.tick = 10;
    shared.frame.head.sensorTime = 3;
    for (auto& hand : shared.frame.hands) {
        hand.pose = shared.frame.head;
        hand.trigger = 0.8f;
        hand.grip = 0.7f;
        hand.stick[0] = 0.4f;
        hand.stick[1] = -0.4f;
        hand.buttons = 0x123;
        hand.touches = 0x456;
        hand.inputValid = true;
    }
}

bool ClearedPose(const Hands::Pose& pose) {
    if (pose.orientationValid || pose.positionValid || pose.sensorTime || pose.tick) return false;
    for (float value : pose.position) if (value != 0) return false;
    for (float value : pose.rotation) if (value != 0) return false;
    return true;
}

bool ClearedFrame(const Hands::TrackingFrame& frame) {
    if (frame.present || frame.mounted || !ClearedPose(frame.head)) return false;
    for (const auto& hand : frame.hands) {
        if (!ClearedPose(hand.pose) || hand.inputValid || hand.trigger || hand.grip ||
            hand.stick[0] || hand.stick[1] || hand.buttons || hand.touches) return false;
    }
    return true;
}

void CheckFinalPublication(HandsIPC::SharedTracking& shared, LONG expectedError, const char* message) {
    Check((InterlockedCompareExchange(&shared.sequence, 0, 0) & 1) == 0,
          "final publication sequence must be even");
    Check(shared.sequence != 246, "host must publish a final frame before exit");
    Check(InterlockedCompareExchange(&shared.hostPid, 0, 0) == 0,
          "exiting host must release its writer claim");
    Check(!shared.connected, "exiting host must mark itself disconnected");
    Check(shared.error == expectedError, "final publication must preserve the expected lifecycle error");
    Check(std::strstr(shared.errorText, message) != nullptr, "final publication must describe its exit reason");
    Check(GetTickCount() - static_cast<DWORD>(shared.heartbeatTick) < 4000,
          "final publication must refresh its heartbeat");
    Check(ClearedFrame(shared.frame), "exiting host must clear all tracked poses and held inputs");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        std::fputs("Usage: hands_ipc_test.exe <path-to-MetaTouchTracking.exe>\n", stderr);
        return 64;
    }
    Mapping mapping;
    if (!mapping.Create()) {
        std::fprintf(stderr, "Cannot create private test mapping (Win32 %lu).\n", GetLastError());
        return 1;
    }
    auto& shared = *mapping.shared;

    // Every case deliberately fails/exits before Tracker::Connect. These tests
    // never initialize Meta Link, submit images, or launch/touch the game.
    unsigned char snapshot[sizeof(HandsIPC::SharedTracking)]{};
    for (int incompatible = 0; incompatible < 4; ++incompatible) {
        mapping.Reset();
        SeedFrame(shared);
        if (incompatible == 0) shared.magic ^= 1;
        if (incompatible == 1) ++shared.version;
        if (incompatible == 2) --shared.bytes;
        if (incompatible == 3) ++shared.gamePid;
        std::memcpy(snapshot, &shared, sizeof(snapshot));
        if (RunHost(argv[1], 71, "incompatible header")) {
            Check(std::memcmp(snapshot, &shared, sizeof(snapshot)) == 0,
                  "incompatible host must not touch any mapping bytes");
        }
    }

    mapping.Reset();
    SeedFrame(shared);
    InterlockedExchange(&shared.hostPid, 0x2345);
    std::memcpy(snapshot, &shared, sizeof(snapshot));
    if (RunHost(argv[1], 72, "duplicate writer")) {
        Check(std::memcmp(snapshot, &shared, sizeof(snapshot)) == 0,
              "duplicate writer must preserve existing ownership and payload");
    }

    mapping.Reset();
    SeedFrame(shared);
    InterlockedExchange(&shared.shutdown, 1);
    if (RunHost(argv[1], 0, "requested shutdown")) {
        CheckFinalPublication(shared, 0, "requested shutdown");
        Check(shared.shutdown == 1, "host must not reset the consumer shutdown request");
    }

    mapping.Reset();
    SeedFrame(shared);
    const LONG staleTick = static_cast<LONG>(GetTickCount() - HandsIPC::ConsumerTimeoutMs - 1000);
    InterlockedExchange(&shared.consumerHeartbeatTick, staleTick);
    if (RunHost(argv[1], 74, "stale consumer heartbeat")) {
        CheckFinalPublication(shared, -91103, "heartbeat timed out");
        Check(shared.consumerHeartbeatTick == staleTick, "host must never update the consumer heartbeat");
    }

    if (failures) std::fprintf(stderr, "Hands IPC lifecycle tests: %d failure(s).\n", failures);
    else std::puts("Hands IPC lifecycle tests passed; Meta runtime and game were not started.");
    return failures ? 1 : 0;
}
