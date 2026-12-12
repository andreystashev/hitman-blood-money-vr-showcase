#pragma once
#include "interaction_game.hpp"
namespace NpcLoot {
// Game-thread adapter; Initialize is called only after the EXE hash check.
bool Initialize(std::uintptr_t exe,const wchar_t* ini,float unitsPerMeter);
void Tick(const InteractionGame::Context& context,bool active);
struct Stats {std::uint32_t actorVisits=0,inventoryProbes=0,spills=0,itemsReleased=0,emptySkips=0,lastActors=0,lastSpills=0;};
Stats Snapshot();
}
