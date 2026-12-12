#pragma once
#include <windows.h>
#include <cstdint>
namespace WeaponModelPose {
constexpr std::uint32_t Version=1;
// Called after the original ModelSpaceBones, before skinning. No engine object
// creation, events or ammo writes are allowed from this render-stage callback.
using Callback=void(__cdecl*)(std::uintptr_t model);
using Register=BOOL(__cdecl*)(std::uint32_t version,Callback callback);
struct State {
    std::uint32_t bytes=sizeof(State),version=Version,tick=0,player=0;
    std::uint32_t ref[2]{};float basis[2][9]{},position[2][3]{}; // native item roots, game units
};
static_assert(sizeof(State)==120);
using Read=BOOL(__cdecl*)(State*);
}
