#pragma once
#include <windows.h>
#include <cstdint>

// One owner hooks the native player update. Consumers run after that update,
// outside skeletal/primitive traversal, even when physical reload is disabled.
namespace PlayerTick {
constexpr std::uint32_t Version = 1;
using Callback = void (__cdecl*)(std::uintptr_t player);
using Register = BOOL (__cdecl*)(std::uint32_t version, Callback callback);
}
