#pragma once
#include <cstdint>
namespace NativeElevator {
bool Initialize(std::uintptr_t executable,float units);
bool Enabled();
using ActorUpdate=void(__thiscall*)(void*);
// Invoked inside the existing actor-frame hook; never install a second hook
// on the same native entry used by hostages.
void UpdateActor(void* actor,ActorUpdate original);
struct Stats {unsigned observed=0,recoveries=0,corrections=0,rejected=0;};
Stats Snapshot();
}
