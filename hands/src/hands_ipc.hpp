#pragma once
#include "hands_tracking.hpp"
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <type_traits>

// The camera and hands hooks share one process; LibOVR shutdown affects the
// whole process. Only MetaTouchTracking.exe owns a runtime session. The game
// consumes this mapping and never initializes/shuts down LibOVR for hands.
namespace HandsIPC {

constexpr uint32_t Magic = 0x53444e48; // Little-endian ASCII "HNDS".
constexpr uint32_t Version = 1;
constexpr DWORD ConsumerTimeoutMs = 5000;

#pragma pack(push, 8)
struct alignas(64) SharedTracking {
    uint32_t magic;
    uint32_t version;
    uint32_t bytes;
    uint32_t gamePid;
    // Only host writes sequence/payload; odd sequence means write in progress.
    // Consumer copies payload between matching even Interlocked sequence reads.
    volatile LONG sequence;
    volatile LONG shutdown;
    volatile LONG heartbeatTick;
    volatile LONG consumerHeartbeatTick;
    volatile LONG connected;
    volatile LONG error;
    // Host claims this with compare/exchange before touching sequence/payload.
    // The consumer must not overwrite it while a claimed host is running.
    volatile LONG hostPid;
    char errorText[512];
    Hands::TrackingFrame frame;
};
#pragma pack(pop)

static_assert(sizeof(LONG) == 4 && sizeof(DWORD) == 4 && sizeof(bool) == 1, "Unexpected Win32 IPC scalar ABI");
static_assert(std::is_standard_layout<Hands::Pose>::value, "Pose IPC must have standard layout");
static_assert(std::is_standard_layout<Hands::Hand>::value, "Hand IPC must have standard layout");
static_assert(std::is_standard_layout<Hands::TrackingFrame>::value, "Frame IPC must have standard layout");
static_assert(std::is_trivially_copyable<Hands::TrackingFrame>::value, "Frame IPC must be copyable");
static_assert(sizeof(Hands::Pose) == 64, "Unexpected pose IPC size");
static_assert(offsetof(Hands::Pose, sensorTime) == 48, "Unexpected pose timestamp offset");
static_assert(offsetof(Hands::Pose, orientationValid) == 60, "Unexpected pose validity offset");
static_assert(sizeof(Hands::Hand) == 96 && offsetof(Hands::Hand, inputValid) == 88, "Unexpected hand IPC ABI");
static_assert(sizeof(Hands::TrackingFrame) == 264, "Unexpected tracking frame IPC size");
static_assert(offsetof(Hands::TrackingFrame, hands) == 64, "Unexpected frame hand offset");
static_assert(offsetof(Hands::TrackingFrame, tick) == 256, "Unexpected frame tick offset");
static_assert(std::is_standard_layout<SharedTracking>::value, "Shared IPC must have standard layout");
static_assert(alignof(SharedTracking) == 64 && sizeof(SharedTracking) == 832, "Unexpected shared IPC size/alignment");
static_assert(offsetof(SharedTracking, sequence) == 16, "Unexpected sequence offset");
static_assert(offsetof(SharedTracking, shutdown) == 20, "Unexpected shutdown offset");
static_assert(offsetof(SharedTracking, heartbeatTick) == 24, "Unexpected host heartbeat offset");
static_assert(offsetof(SharedTracking, consumerHeartbeatTick) == 28, "Unexpected consumer heartbeat offset");
static_assert(offsetof(SharedTracking, connected) == 32, "Unexpected connection offset");
static_assert(offsetof(SharedTracking, error) == 36, "Unexpected error offset");
static_assert(offsetof(SharedTracking, hostPid) == 40, "Unexpected host claim offset");
static_assert(offsetof(SharedTracking, errorText) == 44, "Unexpected error text offset");
static_assert(offsetof(SharedTracking, frame) == 560, "Unexpected frame offset");

inline bool MappingName(DWORD gamePid, wchar_t* destination, size_t characters) {
    if (!gamePid || !destination || !characters) return false;
    const int written = std::swprintf(destination, characters, L"Local\\BloodMoneyHands-%lu", gamePid);
    return written > 0 && static_cast<size_t>(written) < characters;
}

// A separate producer supplies controller poses from the visible compositor
// session. This does not change the camera's image IPC or its renderer binary.
inline bool ActiveMappingName(DWORD gamePid, wchar_t* destination, size_t characters) {
    if (!gamePid || !destination || !characters) return false;
    const int written = std::swprintf(destination, characters, L"Local\\BloodMoneyHandsActive-%lu", gamePid);
    return written > 0 && static_cast<size_t>(written) < characters;
}

inline bool Compatible(const SharedTracking& shared, DWORD gamePid) {
    return shared.magic == Magic && shared.version == Version &&
        shared.bytes == sizeof(SharedTracking) && shared.gamePid == gamePid;
}

} // namespace HandsIPC
