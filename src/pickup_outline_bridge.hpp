#pragma once
#include <windows.h>
#include <cstdint>
// Read-only in-process snapshot. Render code never retains native objects.
namespace PickupOutlineBridge {
constexpr std::uint32_t Version=3;
struct Item {std::uint32_t ref=0,object=0;float basis[9]{},position[3]{};
    // Optional world-space interaction region. Zero radius outlines the mesh.
    float region[3]{},radius=0;
};
struct Frame {
    std::uint32_t bytes=sizeof(Frame),version=Version,tick=0,enabled=0;
    std::uint32_t color=0x509FC4CC;float widthPixels=1.25f;
    Item items[2]{};
};
static_assert(sizeof(Frame)==168,"Pickup outline ABI");
using Read=BOOL (__cdecl*)(Frame*);
}
