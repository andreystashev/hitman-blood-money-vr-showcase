#pragma once
#include <cstdint>
#include "../../src/context_menu_logic.hpp"
#include "../../src/vr_context_ui.hpp"
#include "../../src/vr_quick_inventory.hpp"
#include "native_body_disposal.hpp"
namespace NativeContextMenu {
bool Initialize(std::uintptr_t exe);
// Tap Y uses the advertised action. Hold Y to browse and release to confirm.
// Input ownership is released immediately; native GUI cleanup stays on Pump.
void Observe(bool enabled,bool down,bool cancelMovement,float stick,std::uint32_t tick,int hand=0,bool vrPresentation=false,
             const ContextMenuLogic::GripSample* quickGrip=nullptr,bool yValid=true);
bool Active();
struct GripClaim {bool selected=false;unsigned mask=0;};
GripClaim ClaimedGrips();
bool QuickInventoryActive();
bool ReadQuickInventory(VRQuickInventory::Frame* frame);
bool ReadQuickInventoryAmmo(std::uint32_t serial,std::uint32_t ref,VRQuickInventory::Ammo& ammo);
bool RifleCaseHint(std::uintptr_t player,VRContextUI::Hint&,const VRContextUI::Hint* pending=nullptr);
bool ClosetExitHint(std::uintptr_t player,VRContextUI::Hint&);
void RequestClosetExit();
bool ConsumeMapRequest(); // Worker sends a bounded native M press; never opens XML inside an OSD tick.
bool ConsumeBriefingRequest(); // Native B uses the same bounded input path.
void Pump(); // Verified player/UI thread only, including an ordinary closed OSD.
// The exact controller-selected action, independent of desktop camera hover.
// Call once per interaction frame; nullptr clears the offered hand target.
void Offer(std::uintptr_t player,std::uint32_t playerRef,std::uint64_t generation,
           const BodyDisposal::Target*,const NativeContextActions::Entry*,std::uint32_t tick,
           const VRContextUI::Hint* primary=nullptr);
bool Read(VRContextUI::Menu& output,VRContextUI::Hint* pendingPrimary=nullptr);
const char* Failure();
}
