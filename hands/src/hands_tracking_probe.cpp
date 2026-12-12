#include "hands_tracking.hpp"
#include "hands_ipc.hpp"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cwchar>

namespace {

volatile LONG interrupted = 0;

BOOL WINAPI HandleConsoleEvent(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&interrupted, 1);
    return TRUE;
}

void Usage() {
    std::puts(
        "MetaTouchTracking.exe [--seconds N] [--check]\n"
        "MetaTouchTracking.exe --serve GAME_PID\n"
        "  --seconds N  Sample for N seconds (default 10, range 0 < N <= 3600).\n"
        "  --check      Print one JSON result; wait up to N seconds for both\n"
        "               Touch poses and inputs. Exit 0 only when all are valid.\n"
        "  --serve PID  Serve an existing Local\\BloodMoneyHands-PID mapping\n"
        "               until its consumer stops or game exits. No output.\n"
        "  --help       Show this help.\n"
        "Without --check, print both hand poses/inputs four times per second.\n"
        "Coordinates are metres in Meta floor-level space: +X right, +Y up, -Z forward.\n"
        "This x86 probe submits no images and does not write to the game.");
}

LONG AtomicRead(volatile LONG& value) {
    return InterlockedCompareExchange(&value, 0, 0);
}

void Publish(HandsIPC::SharedTracking& shared, const Hands::TrackingFrame& frame,
             bool connected, int error, const char* errorText) {
    // This process has exclusive ownership of hostPid. Recover a possibly odd
    // sequence left by a dead predecessor without ever publishing during copy.
    const uint32_t previous = static_cast<uint32_t>(AtomicRead(shared.sequence));
    const LONG writing = static_cast<LONG>((previous + 1u) | 1u);
    InterlockedExchange(&shared.sequence, writing);
    shared.frame = frame;
    shared.connected = connected ? 1 : 0;
    shared.error = error;
    std::snprintf(shared.errorText, sizeof(shared.errorText), "%s", errorText);
    shared.heartbeatTick = static_cast<LONG>(GetTickCount());
    // Interlocked operations supply the cross-process memory barrier.
    InterlockedExchange(&shared.sequence, static_cast<LONG>(static_cast<uint32_t>(writing) + 1u));
}

int Serve(DWORD gamePid) {
    // Do not create the mapping: a consumer must initialize the protocol and
    // its heartbeat before launching this process.
    wchar_t name[80];
    if (!HandsIPC::MappingName(gamePid, name, sizeof(name) / sizeof(name[0]))) return 70;
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    if (!mapping) return 70;
    auto* shared = static_cast<HandsIPC::SharedTracking*>(
        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(HandsIPC::SharedTracking)));
    if (!shared) { CloseHandle(mapping); return 70; }
    if (!HandsIPC::Compatible(*shared, gamePid)) {
        UnmapViewOfFile(shared); CloseHandle(mapping); return 71;
    }

    HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, gamePid);
    if (!game) { UnmapViewOfFile(shared); CloseHandle(mapping); return 73; }
    const LONG ownPid = static_cast<LONG>(GetCurrentProcessId());
    if (InterlockedCompareExchange(&shared->hostPid, ownPid, 0) != 0) {
        CloseHandle(game); UnmapViewOfFile(shared); CloseHandle(mapping); return 72;
    }

    Hands::Tracker tracker;
    Hands::TrackingFrame frame{};
    DWORD nextConnect = GetTickCount();
    int exitCode = 0;
    const char* reason = "Hands tracking host stopped.";
    int reasonCode = 0;
    for (;;) {
        const DWORD now = GetTickCount();
        if (!HandsIPC::Compatible(*shared, gamePid)) {
            exitCode = 71; reasonCode = -91101; reason = "Hands IPC protocol changed; host stopped."; break;
        }
        if (AtomicRead(shared->shutdown)) { reason = "Hands consumer requested shutdown."; break; }
        const DWORD gameState = WaitForSingleObject(game, 0);
        if (gameState != WAIT_TIMEOUT) {
            reason = gameState == WAIT_OBJECT_0 ? "Game exited; hands tracking host stopped."
                                                : "Game process wait failed; hands tracking host stopped.";
            if (gameState != WAIT_OBJECT_0) { exitCode = 73; reasonCode = -91102; }
            break;
        }
        const DWORD consumerHeartbeat = static_cast<DWORD>(AtomicRead(shared->consumerHeartbeatTick));
        // Read time after the heartbeat: the consumer can publish on the next
        // millisecond while this loop is checking protocol/process state.
        if (GetTickCount() - consumerHeartbeat > HandsIPC::ConsumerTimeoutMs) {
            exitCode = 74; reasonCode = -91103; reason = "Hands consumer heartbeat timed out; host stopped."; break;
        }
        if (AtomicRead(interrupted)) { exitCode = 130; reason = "Hands tracking host interrupted."; break; }

        // Signed difference handles GetTickCount's 49-day wrap for this short
        // retry interval. Connect failures retain their real runtime error.
        if (!tracker.Connected() && static_cast<LONG>(now - nextConnect) >= 0) {
            tracker.Connect();
            nextConnect = GetTickCount() + 1000;
        }
        if (tracker.Connected()) {
            tracker.Sample(frame);
        } else {
            frame = {};
            frame.tick = GetTickCount();
        }
        Publish(*shared, frame, tracker.Connected(), tracker.ErrorCode(), tracker.ErrorText());
        Sleep(5);
    }

    // Clearing the last published frame prevents the consumer from reusing
    // a held trigger or stale hand after this process relinquishes ownership.
    frame = {};
    frame.tick = GetTickCount();
    Publish(*shared, frame, false, reasonCode, reason);
    tracker.Disconnect();
    InterlockedCompareExchange(&shared->hostPid, 0, ownPid);
    CloseHandle(game);
    UnmapViewOfFile(shared);
    CloseHandle(mapping);
    return exitCode;
}

void JsonString(const char* value) {
    std::putchar('"');
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(value); *p; ++p) {
        if (*p == '"' || *p == '\\') {
            std::putchar('\\'); std::putchar(*p);
        } else if (*p < 0x20) {
            std::printf("\\u%04x", static_cast<unsigned int>(*p));
        } else {
            std::putchar(*p);
        }
    }
    std::putchar('"');
}

const char* Boolean(bool value) { return value ? "true" : "false"; }

void JsonPose(const Hands::Pose& pose) {
    std::printf("{\"orientation_valid\":%s,\"position_valid\":%s,\"position_m\":[%.6f,%.6f,%.6f],"
                "\"rotation\":[", Boolean(pose.orientationValid), Boolean(pose.positionValid),
                pose.position[0], pose.position[1], pose.position[2]);
    for (int i = 0; i < 9; ++i) std::printf("%s%.6f", i ? "," : "", pose.rotation[i]);
    std::printf("],\"sensor_time\":%.6f,\"tick\":%lu}", pose.sensorTime, pose.tick);
}

void JsonHand(const Hands::Hand& hand) {
    std::printf("{\"pose\":");
    JsonPose(hand.pose);
    std::printf(",\"input_valid\":%s,\"trigger\":%.6f,\"grip\":%.6f,"
                "\"stick\":[%.6f,%.6f],\"buttons\":%u,\"touches\":%u}",
                Boolean(hand.inputValid), hand.trigger, hand.grip, hand.stick[0], hand.stick[1],
                static_cast<unsigned int>(hand.buttons), static_cast<unsigned int>(hand.touches));
}

bool CompleteFrame(const Hands::TrackingFrame& frame) {
    return frame.present && frame.head.orientationValid &&
        frame.hands[Hands::Left].pose.orientationValid && frame.hands[Hands::Left].pose.positionValid &&
        frame.hands[Hands::Right].pose.orientationValid && frame.hands[Hands::Right].pose.positionValid &&
        frame.hands[Hands::Left].inputValid && frame.hands[Hands::Right].inputValid;
}

void JsonResult(const Hands::Tracker& tracker, const Hands::TrackingFrame& frame,
                bool complete, bool cancelled, unsigned int samples, ULONGLONG elapsed) {
    std::printf("{\"ok\":%s,\"interrupted\":%s,\"connected\":%s,\"present\":%s,"
                "\"mounted\":%s,\"samples\":%u,\"elapsed_ms\":%llu,\"tick\":%lu,"
                "\"error_code\":%d,\"error\":",
                Boolean(complete), Boolean(cancelled), Boolean(tracker.Connected()),
                Boolean(frame.present), Boolean(frame.mounted), samples, elapsed, frame.tick, tracker.ErrorCode());
    JsonString(tracker.ErrorText());
    const auto& diagnostics=tracker.Diagnostics();
    std::printf(",\"source\":\"invisible_session\",\"visible\":%s,\"raw_head_flags\":%u,"
                "\"raw_hand_flags\":[%u,%u],\"connected_controllers\":%u,"
                "\"input_results\":[%d,%d],\"input_controller_types\":[%u,%u]",
                Boolean(diagnostics.visible), diagnostics.headStatus,
                diagnostics.handStatus[0], diagnostics.handStatus[1], diagnostics.connectedControllers,
                diagnostics.inputResults[0], diagnostics.inputResults[1],
                diagnostics.inputControllerTypes[0], diagnostics.inputControllerTypes[1]);
    std::printf(",\"head\":"); JsonPose(frame.head);
    std::printf(",\"left\":"); JsonHand(frame.hands[Hands::Left]);
    std::printf(",\"right\":"); JsonHand(frame.hands[Hands::Right]);
    std::puts("}");
}

void TextHand(const char* name, const Hands::Hand& hand) {
    const auto& pose = hand.pose;
    std::printf("  %s tracked=%d input=%d p=(%+.3f,%+.3f,%+.3f)m back=(%+.3f,%+.3f,%+.3f) "
                "trigger=%.3f grip=%.3f stick=(%+.3f,%+.3f) buttons=0x%08x touches=0x%08x\n",
                name, pose.orientationValid && pose.positionValid, hand.inputValid,
                pose.position[0], pose.position[1], pose.position[2],
                pose.rotation[2], pose.rotation[5], pose.rotation[8],
                hand.trigger, hand.grip, hand.stick[0], hand.stick[1],
                static_cast<unsigned int>(hand.buttons), static_cast<unsigned int>(hand.touches));
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    double seconds = 10.0;
    bool check = false;
    bool secondsSpecified = false;
    DWORD servePid = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--check") == 0) {
            check = true;
        } else if (std::wcscmp(argv[i], L"--seconds") == 0 && i + 1 < argc) {
            secondsSpecified = true;
            wchar_t* end = nullptr;
            errno = 0;
            seconds = std::wcstod(argv[++i], &end);
            if (errno || !end || end == argv[i] || *end || !std::isfinite(seconds) || seconds <= 0 || seconds > 3600) {
                std::fputs("Invalid --seconds value.\n", stderr); Usage(); return 64;
            }
        } else if (std::wcscmp(argv[i], L"--serve") == 0 && i + 1 < argc && !servePid) {
            wchar_t* end = nullptr;
            errno = 0;
            const unsigned long long parsed = std::wcstoull(argv[++i], &end, 10);
            if (errno || !end || end == argv[i] || *end || argv[i][0] < L'0' || argv[i][0] > L'9' ||
                !parsed || parsed > 0xffffffffull) {
                std::fputs("Invalid --serve PID.\n", stderr); Usage(); return 64;
            }
            servePid = static_cast<DWORD>(parsed);
        } else if (std::wcscmp(argv[i], L"--help") == 0 || std::wcscmp(argv[i], L"-h") == 0) {
            Usage(); return 0;
        } else {
            std::fputs("Unknown or incomplete argument.\n", stderr); Usage(); return 64;
        }
    }

    if (servePid && (check || secondsSpecified)) {
        std::fputs("--serve cannot be combined with --check or --seconds.\n", stderr); Usage(); return 64;
    }

    SetConsoleCtrlHandler(HandleConsoleEvent, TRUE);
    if (servePid) {
        const int result = Serve(servePid);
        SetConsoleCtrlHandler(HandleConsoleEvent, FALSE);
        return result;
    }
    Hands::Tracker tracker;
    Hands::TrackingFrame frame{};
    unsigned int samples = 0;
    const ULONGLONG start = GetTickCount64();
    const ULONGLONG duration = static_cast<ULONGLONG>(seconds * 1000.0);
    ULONGLONG nextConnect = start, nextPrint = start;
    bool complete = false, everComplete = false;
    if (!check) std::puts("Meta Touch tracking probe: left=0, right=1. Ctrl+C to stop.");

    // A first connection/sample is attempted even for a sub-millisecond timeout.
    do {
        const ULONGLONG now = GetTickCount64();
        if (!tracker.Connected() && now >= nextConnect) {
            tracker.Connect();
            nextConnect = GetTickCount64() + 1000;
        }
        if (tracker.Connected()) {
            tracker.Sample(frame);
            ++samples;
        } else {
            frame = {};
            frame.tick = GetTickCount();
        }
        complete = CompleteFrame(frame);
        everComplete = everComplete || complete;
        if (check && complete) break;
        if (!check && now >= nextPrint) {
            std::printf("t=%.3fs connected=%d present=%d mounted=%d head_orientation=%d head_position=%d error=%d %s\n",
                        (GetTickCount64() - start) / 1000.0, tracker.Connected(), frame.present, frame.mounted,
                        frame.head.orientationValid, frame.head.positionValid, tracker.ErrorCode(), tracker.ErrorText());
            const auto& diagnostics=tracker.Diagnostics();
            std::printf("  source=invisible_session visible=%d headFlags=0x%x handFlags=0x%x/0x%x connectedControllers=0x%x inputResults=%d/%d inputTypes=0x%x/0x%x\n",
                        diagnostics.visible, diagnostics.headStatus, diagnostics.handStatus[0], diagnostics.handStatus[1],
                        diagnostics.connectedControllers, diagnostics.inputResults[0], diagnostics.inputResults[1],
                        diagnostics.inputControllerTypes[0], diagnostics.inputControllerTypes[1]);
            TextHand("left ", frame.hands[Hands::Left]);
            TextHand("right", frame.hands[Hands::Right]);
            std::fflush(stdout);
            nextPrint = GetTickCount64() + 250;
        }
        Sleep(10);
    } while (GetTickCount64() - start < duration && !InterlockedCompareExchange(&interrupted, 0, 0));

    const bool cancelled = InterlockedCompareExchange(&interrupted, 0, 0) != 0;
    if (check) {
        JsonResult(tracker, frame, complete && !cancelled, cancelled, samples, GetTickCount64() - start);
    } else {
        std::printf("Finished: samples=%u both_hands_and_inputs_observed=%d; %s\n",
                    samples, everComplete, tracker.ErrorText());
    }
    SetConsoleCtrlHandler(HandleConsoleEvent, FALSE);
    if (cancelled) return 130;
    if (check ? complete : everComplete) return 0;
    return samples ? 3 : 2;
}
