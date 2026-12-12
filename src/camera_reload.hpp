#pragma once
#include <windows.h>
#include <cstdint>
#include <d3d9.h>

// Read-only render snapshot for independent world-space VR overlays. This
// exposes the already-rendered eye camera, never calls a cached game object.
namespace CameraReload {
constexpr std::uint32_t Version=1;
struct View {
    std::uint32_t bytes=sizeof(View),version=Version;
    float basis[9]{},position[3]{},fov[4]{};
    std::uint32_t tick=0,generation=0,valid=0;
};
static_assert(sizeof(View)==84,"Camera reload view ABI changed");
using ReadView=BOOL (__cdecl*)(View*);
using DrawOverlay=void (__cdecl*)(IDirect3DDevice9*,IDirect3DSurface9*);
using RegisterOverlay=BOOL (__cdecl*)(std::uint32_t,DrawOverlay);
}
