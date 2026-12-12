#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <cerrno>
#include <cstdio>
#include <cwchar>
#include "MinHook.h"
#include "hands_ipc.hpp"
#include "hands_ovr_frame.hpp"

static_assert(sizeof(void*) == 8, "The existing Meta compositor is an x64 process.");
static_assert(sizeof(ovrTrackingState) == 312, "Unexpected LibOVR tracking ABI.");

namespace {
constexpr int kWaitingRuntime = -91201;
constexpr int kRuntimeExport = -91202;
constexpr int kHookFailed = -91203;
constexpr int kNotVisible = -91204;
constexpr int kNoHands = -91205;
constexpr int kInvalidHead = -91206;
constexpr int kInvalidInput = -91207;
constexpr int kWaitingStatus = -91208;
constexpr int kConsumerStopped = -91209;
constexpr int kDisplayLost = -91210;

SRWLOCK stateLock = SRWLOCK_INIT;
volatile LONG callbackBusy = 0;
HandsIPC::SharedTracking* shared = nullptr;
HANDLE mapping = nullptr;
HANDLE game = nullptr;
DWORD gamePid = 0;
DWORD mappingOpenedTick = 0;
decltype(&ovr_GetSessionStatus) originalStatus = nullptr;
decltype(&ovr_GetTrackingState) getTracking = nullptr;
decltype(&ovr_GetTimeInSeconds) getTime = nullptr;
decltype(&ovr_GetInputState) getInput = nullptr;
decltype(&ovr_GetConnectedControllerTypes) getControllers = nullptr;
void* statusTarget = nullptr;

LONG AtomicRead(volatile LONG& value) {
    return InterlockedCompareExchange(&value, 0, 0);
}

DWORD ParseGamePid() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 0;
    DWORD pid = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--pid") || i + 1 >= argc) continue;
        wchar_t* end = nullptr;
        errno = 0;
        const unsigned long long value = std::wcstoull(argv[++i], &end, 10);
        if (!errno && end != argv[i] && !*end && argv[i][0] >= L'0' &&
            argv[i][0] <= L'9' && value && value <= 0xffffffffull && !pid) {
            pid = static_cast<DWORD>(value);
        } else { pid = 0; break; }
    }
    LocalFree(argv);
    return pid;
}

// stateLock is held by every caller; the hostPid claim makes us the sole
// cross-process writer. Sequence repair is safe only after that claim.
void Publish(const Hands::TrackingFrame& frame, bool connected, int error,
             const char* reason, const Hands::TrackingDiagnostics* diagnostics = nullptr,
             const ovrSessionStatus* status = nullptr) {
    if (!shared || AtomicRead(shared->hostPid) != static_cast<LONG>(GetCurrentProcessId())) return;
    const auto previous = static_cast<uint32_t>(AtomicRead(shared->sequence));
    const LONG writing = static_cast<LONG>((previous + 1u) | 1u);
    InterlockedExchange(&shared->sequence, writing);
    shared->frame = frame;
    shared->connected = connected ? 1 : 0;
    shared->error = error;
    if (diagnostics) {
        std::snprintf(shared->errorText, sizeof(shared->errorText),
            "source=compositor visible=%d present=%d mounted=%d lost=%d head=0x%08x "
            "left=0x%08x right=0x%08x controllers=0x%08x "
            "inputL=%d inputR=%d typeL=0x%08x typeR=0x%08x; %s",
            diagnostics->visible, status ? status->HmdPresent != 0 : frame.present,
            status ? status->HmdMounted != 0 : frame.mounted, status ? status->DisplayLost != 0 : false,
            diagnostics->headStatus, diagnostics->handStatus[0], diagnostics->handStatus[1],
            diagnostics->connectedControllers, diagnostics->inputResults[0], diagnostics->inputResults[1],
            diagnostics->inputControllerTypes[0], diagnostics->inputControllerTypes[1], reason);
    } else {
        std::snprintf(shared->errorText, sizeof(shared->errorText), "source=compositor; %s", reason);
    }
    shared->heartbeatTick = static_cast<LONG>(GetTickCount());
    InterlockedExchange(&shared->sequence, static_cast<LONG>(static_cast<uint32_t>(writing) + 1u));
}

ovrResult OVR_CDECL StatusHook(ovrSession session, ovrSessionStatus* status) {
    // Return the compositor's exact result, leaving its status and session
    // untouched. The supplied live session is used only during this callback.
    const ovrResult result = originalStatus(session, status);
    if (InterlockedCompareExchange(&callbackBusy, 1, 0) != 0) return result;
    if (!TryAcquireSRWLockExclusive(&stateLock)) {
        InterlockedExchange(&callbackBusy, 0);
        return result;
    }
    if (shared && !AtomicRead(shared->shutdown) && session && status) {
        Hands::TrackingFrame frame{};
        frame.tick = GetTickCount();
        if (OVR_FAILURE(result)) {
            Publish(frame, false, result, "ovr_GetSessionStatus failed.");
        } else {
            const ovrTrackingState tracking = getTracking(session, getTime(), ovrFalse);
            Hands::TrackingDiagnostics diagnostics{};
            const auto decoded = HandsOVR::ReadFrame(session, tracking, *status, getInput,
                getControllers, frame.tick, Hands::TrackingSource::CompositorSession, frame, diagnostics);
            int error = 0;
            const char* reason = "Touch poses and inputs sampled from the camera compositor session.";
            if (status->DisplayLost || status->ShouldQuit) {
                frame.head = {}; frame.hands[0] = {}; frame.hands[1] = {};
                error = kDisplayLost; reason = "Compositor requested shutdown or display was lost.";
            } else if (!status->HmdMounted || !status->IsVisible) {
                frame.head = {}; frame.hands[0] = {}; frame.hands[1] = {};
                error = kNotVisible; reason = "Wear the HMD and close Link Dash/Desktop to enable hands.";
            } else if (decoded == HandsOVR::FrameResult::InvalidHead) {
                error = kInvalidHead; reason = "Compositor head pose is not valid.";
            } else if (decoded == HandsOVR::FrameResult::NoHands) {
                error = kNoHands; reason = "No complete Touch hand pose in compositor session.";
            } else if (decoded == HandsOVR::FrameResult::InvalidInput) {
                error = kInvalidInput; reason = "Touch input unavailable; invalid input was cleared.";
            } else if (decoded == HandsOVR::FrameResult::OneHand) {
                reason = "One Touch hand tracked; the missing hand is cleared.";
            }
            Publish(frame, true, error, reason, &diagnostics, status);
        }
    }
    ReleaseSRWLockExclusive(&stateLock);
    InterlockedExchange(&callbackBusy, 0);
    return result;
}

bool ClaimWriter() {
    const LONG ownPid = static_cast<LONG>(GetCurrentProcessId());
    const LONG previous = AtomicRead(shared->hostPid);
    if (previous == ownPid) return true;
    if (previous) {
        // Access denied or an unknown PID is insufficient evidence to steal a
        // live mapping. ERROR_INVALID_PARAMETER means the PID does not exist.
        HANDLE previousHost = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(previous));
        bool dead = previousHost ? WaitForSingleObject(previousHost, 0) == WAIT_OBJECT_0
                                 : GetLastError() == ERROR_INVALID_PARAMETER;
        if (previousHost) CloseHandle(previousHost);
        if (!dead) return false;
    }
    return InterlockedCompareExchange(&shared->hostPid, ownPid, previous) == previous;
}

bool OpenMapping() {
    wchar_t name[96]{};
    if (!HandsIPC::ActiveMappingName(gamePid, name, sizeof(name) / sizeof(name[0]))) return false;
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        sizeof(HandsIPC::SharedTracking), name);
    if (!mapping) return false;
    const bool created = GetLastError() != ERROR_ALREADY_EXISTS;
    shared = static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(mapping,
        FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HandsIPC::SharedTracking)));
    if (!shared) { CloseHandle(mapping); mapping = nullptr; return false; }
    if (created) {
        // Publish initialization last. Consumers only use fully compatible maps.
        shared->version = HandsIPC::Version;
        shared->bytes = sizeof(*shared);
        shared->gamePid = gamePid;
        MemoryBarrier();
        shared->magic = HandsIPC::Magic;
    }
    if (!HandsIPC::Compatible(*shared, gamePid) || AtomicRead(shared->shutdown) || !ClaimWriter()) {
        UnmapViewOfFile(shared); CloseHandle(mapping);
        shared = nullptr; mapping = nullptr; return false;
    }
    mappingOpenedTick = GetTickCount();
    Hands::TrackingFrame frame{};
    frame.tick = mappingOpenedTick;
    Publish(frame, false, kWaitingRuntime, "Waiting for the existing x64 camera runtime.");
    return true;
}

void CloseMapping(const char* reason) {
    if (!shared) return;
    Hands::TrackingFrame empty{};
    empty.tick = GetTickCount();
    Publish(empty, false, kConsumerStopped, reason);
    InterlockedCompareExchange(&shared->hostPid, 0, static_cast<LONG>(GetCurrentProcessId()));
    UnmapViewOfFile(shared); CloseHandle(mapping);
    shared = nullptr; mapping = nullptr;
}

bool InstallHook() {
    HMODULE runtime = GetModuleHandleW(L"LibOVRRT64_1.dll");
    if (!runtime) return false;
    auto status = reinterpret_cast<decltype(&ovr_GetSessionStatus)>(GetProcAddress(runtime, "ovr_GetSessionStatus"));
    getTracking = reinterpret_cast<decltype(getTracking)>(GetProcAddress(runtime, "ovr_GetTrackingState"));
    getTime = reinterpret_cast<decltype(getTime)>(GetProcAddress(runtime, "ovr_GetTimeInSeconds"));
    getInput = reinterpret_cast<decltype(getInput)>(GetProcAddress(runtime, "ovr_GetInputState"));
    getControllers = reinterpret_cast<decltype(getControllers)>(GetProcAddress(runtime, "ovr_GetConnectedControllerTypes"));
    Hands::TrackingFrame empty{}; empty.tick = GetTickCount();
    if (!status || !getTracking || !getTime || !getInput) {
        Publish(empty, false, kRuntimeExport, "Installed camera runtime lacks a required tracking export.");
        return false;
    }
    // Retain code pages for the hook's lifetime if the camera closes its session.
    // This does not initialize/create/destroy/shutdown any runtime session.
    HMODULE retained = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(status), &retained)) return false;
    const auto initialize = MH_Initialize();
    if (initialize != MH_OK && initialize != MH_ERROR_ALREADY_INITIALIZED) {
        Publish(empty, false, kHookFailed, "Cannot initialize the isolated tracking hook."); return false;
    }
    statusTarget = reinterpret_cast<void*>(status);
    auto hook = originalStatus ? MH_ERROR_ALREADY_CREATED : MH_CreateHook(statusTarget,
        reinterpret_cast<void*>(&StatusHook), reinterpret_cast<void**>(&originalStatus));
    if (hook == MH_OK || hook == MH_ERROR_ALREADY_CREATED) hook = MH_EnableHook(statusTarget);
    if (hook != MH_OK) {
        char message[160]{};
        std::snprintf(message, sizeof(message), "Cannot hook existing ovr_GetSessionStatus (MinHook %d).", hook);
        Publish(empty, false, kHookFailed, message); return false;
    }
    Publish(empty, false, kWaitingStatus, "Waiting for a camera compositor session-status call.");
    return true;
}

DWORD WINAPI Worker(void*) {
    gamePid = ParseGamePid();
    if (!gamePid) return 64;
    game = OpenProcess(SYNCHRONIZE, FALSE, gamePid);
    if (!game) return 73;
    bool hooked = false;
    DWORD nextOpen = GetTickCount();
    for (;;) {
        if (WaitForSingleObject(game, 0) != WAIT_TIMEOUT) break;
        AcquireSRWLockExclusive(&stateLock);
        if (!shared && static_cast<LONG>(GetTickCount() - nextOpen) >= 0) {
            OpenMapping(); nextOpen = GetTickCount() + 1000;
        }
        if (shared) {
            const DWORD heartbeat = static_cast<DWORD>(AtomicRead(shared->consumerHeartbeatTick));
            const DWORD now = GetTickCount();
            const bool consumerExpired = heartbeat ? now - heartbeat > HandsIPC::ConsumerTimeoutMs
                : now - mappingOpenedTick > HandsIPC::ConsumerTimeoutMs;
            if (AtomicRead(shared->shutdown) || !HandsIPC::Compatible(*shared, gamePid) || consumerExpired) {
                CloseMapping("Hands consumer stopped; relay is waiting for a consumer.");
                nextOpen = now + 1000;
            } else if (!hooked) {
                hooked = InstallHook();
            } else if (now - static_cast<DWORD>(AtomicRead(shared->heartbeatTick)) > 1000) {
                Hands::TrackingFrame empty{}; empty.tick = now;
                Publish(empty, false, kWaitingStatus, "Camera compositor is not polling session status.");
            }
        }
        ReleaseSRWLockExclusive(&stateLock);
        Sleep(hooked ? 100 : 250);
    }
    AcquireSRWLockExclusive(&stateLock);
    CloseMapping("Game exited; active-session hands relay stopped.");
    ReleaseSRWLockExclusive(&stateLock);
    CloseHandle(game); game = nullptr;
    // Keep the harmless forwarding hook and its trampoline alive until the
    // compositor exits. Never shut down its runtime or stop its process.
    return 0;
}
} // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
    }
    return TRUE;
}
