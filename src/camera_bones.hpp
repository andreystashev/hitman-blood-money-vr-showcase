#pragma once
#include <windows.h>
#include <cstdint>

// The camera owns the native first-person bone detour and its loading guards.
// Optional render consumers call next for each conversion, including temporary
// transitions. next retains those guards and bypasses this consumer to avoid
// recursion. Modules and callbacks remain loaded until process exit.
namespace CameraBones {
constexpr std::uint32_t Version=1;
using Convert=void (__cdecl*)(int pass);
using Render=void (__cdecl*)(int pass,Convert next);
using Register=BOOL (__cdecl*)(std::uint32_t version,Render render);
}
