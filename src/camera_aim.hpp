#pragma once
#include <windows.h>
#include <cstdint>

// Read-only in-process bridge; no compositor/image IPC changes.
namespace CameraAim {
constexpr std::uint32_t Version=2;
constexpr unsigned LaserUpgradeShift=8; // Per-hand purchase flags, independent of the surface-hit laserMask.
constexpr unsigned ShotgunShift=10; // Per-hand selection of the native OSD shotgun sprite.
constexpr bool Shotgun(int weaponType){return weaponType==7||weaponType==26;}
struct Targets {
    std::uint32_t bytes,version,tick,validMask;
    float world[2][3]; // left, right; populated by native weapon collision.
    std::uint32_t laserMask=0; // Purchased upgrade with a fresh surface hit.
};
static_assert(sizeof(Targets)==44,"Camera aim ABI changed");
using ReadTargets=BOOL (__cdecl*)(Targets*);
using RegisterTargets=BOOL (__cdecl*)(std::uint32_t,ReadTargets);
}
