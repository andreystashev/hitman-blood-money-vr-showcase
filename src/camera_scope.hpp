#pragma once
#include <windows.h>
#include <cstdint>

// In-process bridge for the hands module's scope transitions. The camera
// invokes Update on the engine camera thread after its original native tick,
// before enforcing normal first person. Game actions belong in this callback,
// never in the tracking worker. Modules remain loaded until process exit.
namespace CameraScope {
constexpr std::uint32_t Version=1;
using Update=void (__cdecl*)(std::uintptr_t camera,BOOL vrEnabled);
struct View {
    std::uint32_t bytes=sizeof(View),version=Version;
    float basis[9]{},position[3]{};
    std::uint32_t tick=0,valid=0;
};
static_assert(sizeof(View)==64,"Camera scope view ABI changed");
// Read-only rendered scope view: forward/up/right rows in Glacier world
// coordinates, with the optic origin in game units. No native player aiming.
using ReadView=BOOL (__cdecl*)(View*);
using RegisterUpdate=BOOL (__cdecl*)(std::uint32_t version,Update update,ReadView readView);
}
