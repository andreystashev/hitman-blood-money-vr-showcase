#pragma once
#include "physical_melee_logic.hpp"
namespace MeleeAudio {
void Configure(float volume);
// Startup only: decode the original finite attack crackle beside this INI.
// Missing/invalid assets retain the scene's native electrical sound fallback.
bool LoadStunAsset(const wchar_t* settingsIni);
// Bits 0/1/2: decoded fist / weapon / blade PCM, from override or local game.
unsigned ImpactAssets();
// Returns true when the packaged asset owns playback, including silent frames.
// Per-hand finite voices stop on inactive and repeat only after real completion.
bool TickStun(unsigned hand,bool active,float pan,float distanceMeters,bool& started);
// Original local contact cues, with mod-owned synthesis as a per-clip fallback.
bool Play(PhysicalMeleeLogic::Family,float strength,float pan,float distanceMeters);
// Original inventory cues decoded at startup and played in the selected hand.
void LoadInventoryAssets();
enum class InventoryCue {Take,Store,Scroll,Denied,AmmoReach,Painkillers,Adrenaline,Count};
void PlayInventoryCue(unsigned hand,InventoryCue cue);

inline void PlayInventory(unsigned hand,bool stored){PlayInventoryCue(hand,stored?InventoryCue::Store:InventoryCue::Take);}
}
