#pragma once
#include <cstdint>
// Item records shared by the wrist inventory and native item adapter.
namespace VRInventoryUI {
enum Flag:std::uint32_t {Equippable=1,Firearm=2,Melee=4,Optic=8,Stowable=16,SelfUse=32,Briefing=64,TwoHanded=128};
struct Item {std::uint32_t ref=0;std::int32_t type=-1;std::uint32_t flags=0;wchar_t name[64]{};};
}
