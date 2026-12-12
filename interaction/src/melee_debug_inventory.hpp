#pragma once
#include "interaction_game.hpp"
namespace MeleeDebugInventory {
void Initialize(std::uintptr_t exe,const wchar_t* ini);
// Game thread only; automatic once per scene, Insert refills missing tools.
void Tick(const InteractionGame::Context&);
struct Stats {bool enabled=false,ready=false;unsigned templates=0,given=0,existing=0,failed=0,pending=0,lastFailure=0;int lastType=-1;};
Stats Snapshot();
}
