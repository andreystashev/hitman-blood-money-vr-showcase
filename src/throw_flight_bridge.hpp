#pragma once
#include <windows.h>
#include <cstdint>
namespace ThrowFlightBridge {
constexpr std::uint32_t Version=1;
// Optional x86 game-thread bridge. The receiver independently validates the
// exact scene, REF, geometry and active native body before assisting a flight.
using Register=BOOL(__cdecl*)(std::uint32_t version,std::uint32_t player,
                            std::uint32_t ref,std::uint32_t object);
}
