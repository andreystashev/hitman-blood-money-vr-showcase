#pragma once

#include <cstdint>

// Captures two original game renders for stereo debugging without a VR runtime.
// The worker calls Start/Cancel/Tick; the D3D9 render thread calls Save.
namespace StereoSnapshot {
struct Stats {
    bool active;
    uint32_t leftSaved;
    uint32_t rightSaved;
    int32_t error; // Windows error code; zero when no error has occurred.
};

void Initialize(const wchar_t* folder, void (*log)(const char*));
bool Active();
void Start();
void Cancel();
void Tick();
bool Save(int eye, const uint8_t* bgra, uint32_t width, uint32_t height,
          uint32_t stride);
Stats Snapshot();
}
