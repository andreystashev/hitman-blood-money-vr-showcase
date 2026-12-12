#pragma once
#include <windows.h>
#include <cstdint>

// Read-only in-process bridge. Both modules use the camera's same calibrated
// tracking origin, even if F7 or F9 changes it after hands become available.
namespace CameraHands {
constexpr uint32_t Version=3; // Floor-level position and yaw-only neutral rotation.
struct Reference {
    uint32_t bytes,version;
    float rotation[9];
    float position[3];
    uint32_t tick,ready;
    uint32_t translation;
};
static_assert(sizeof(Reference)==68,"Camera/hands reference ABI changed");
using ReadReference=BOOL (__cdecl*)(Reference*);
}
