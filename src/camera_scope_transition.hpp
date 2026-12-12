#pragma once
#include <windows.h>
#include <cstdint>

// CameraPolicy is the sole owner of the native mode-setter detour. The hands
// module registers its scope policy here instead of installing a second hook.
// The filter runs synchronously on the native camera thread, before cleanup,
// with the original native return address and the transition guard active.
// It may inspect state and return a replacement mode; it must not change modes
// itself. A callback belongs to a module kept loaded until process exit.
namespace CameraScopeTransition {
constexpr std::uint32_t Version=1;
using Filter=int (__cdecl*)(std::uintptr_t camera,int requestedMode,std::uintptr_t nativeReturnAddress);
using Register=BOOL (__cdecl*)(std::uint32_t version,Filter filter);
}
