#pragma once
#include <windows.h>
#include <cstdint>

namespace Hands {

constexpr int Left = 0;
constexpr int Right = 1;

// Native Meta tracking space: metres, +X right, +Y up, -Z forward.
// rotation is a row-major device-to-tracking matrix (right/up/back columns),
// matching the camera prototype's HeadPose.r. A cleared pose is invalid.
struct Pose {
    float rotation[9]{};
    float position[3]{};
    double sensorTime = 0;
    DWORD tick = 0;
    bool orientationValid = false;
    bool positionValid = false;
};

struct Hand {
    Pose pose{};
    float trigger = 0;
    float grip = 0;
    float stick[2]{};
    // Raw LibOVR masks restricted to this hand; values retain SDK bit numbers.
    uint32_t buttons = 0;
    uint32_t touches = 0;
    bool inputValid = false;
};

struct TrackingFrame {
    Pose head{};
    Hand hands[2]{}; // Left = 0, Right = 1.
    DWORD tick = 0;
    bool present = false;
    bool mounted = false;
};

enum class TrackingSource : uint32_t { None = 0, InvisibleSession = 1, CompositorSession = 2 };

// Kept outside TrackingFrame so the deployed hands IPC v1 remains unchanged.
// These are raw runtime results, including cases where pose validation rejects
// the hand. They distinguish a sleeping controller from a focus/SDK problem.
struct TrackingDiagnostics {
    TrackingSource source = TrackingSource::None;
    uint32_t headStatus = 0;
    uint32_t handStatus[2]{};
    uint32_t connectedControllers = 0;
    uint32_t inputControllerTypes[2]{};
    int32_t inputResults[2]{};
    DWORD tick = 0;
    bool visible = false;
};

// Tracking-only x86 session using the user's installed Meta Link runtime.
// It does not submit images or take compositor focus. Use one calling thread.
// Instantiate only in the dedicated host/probe executable: LibOVR's global
// shutdown would also destroy a camera session in the same game process.
class Tracker {
public:
    Tracker();
    ~Tracker();
    Tracker(const Tracker&) = delete;
    Tracker& operator=(const Tracker&) = delete;

    bool Connect();
    // True when head orientation and at least one complete hand pose are valid.
    // Each hand requires its own orientation AND position tracking flags.
    // Missing/invalid hands are cleared, including inputs. Input API failure
    // preserves usable poses, clears inputs and is reported by ErrorCode/Text.
    // A false result preserves a valid head and raw diagnostics even when no
    // hand is tracked. Invalid hands/inputs are always cleared individually.
    bool Sample(TrackingFrame& out);
    void Disconnect();
    bool Connected() const;
    int ErrorCode() const;
    const char* ErrorText() const;
    const TrackingDiagnostics& Diagnostics() const;

private:
    struct Impl;
    Impl* impl_;
};

} // namespace Hands
