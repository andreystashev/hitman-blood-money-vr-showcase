#pragma once
#include <windows.h>
#include <cstdint>
namespace InventoryObserver {
constexpr std::uint32_t Version=1;
using Notify=void(__cdecl*)(void*);
using Register=BOOL(__cdecl*)(std::uint32_t,Notify before,Notify after);
}
