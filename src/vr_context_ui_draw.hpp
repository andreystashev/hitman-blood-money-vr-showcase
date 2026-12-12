#pragma once
#include <cstdint>
struct IDirect3DDevice9;struct IDirect3DSurface9;
namespace VRContextUI { struct Frame; }
namespace VRQuickInventory { struct Frame; }
namespace VRWristRing { struct Wrist; }
namespace NativeInventoryMesh { struct Source; }
namespace VRContextUIDraw {
struct Stats {std::uint64_t frames=0,vitals=0,watch=0,hints=0,leftWristFrames=0,palmDraws=0,pdaDraws=0,pdaPreviews=0,inventoryDraws=0,nativeMenus=0,weaponIcons[2]{},weaponAmmo[2]{},ringModels=0,ringFrames=0,ringTextured=0;};
Stats Snapshot();
void ResetRingDevice();
void PrepareInventory(const VRQuickInventory::Frame&,const NativeInventoryMesh::Source&,std::uint32_t pair);
using Project=bool(*)(const float*,float*,void*);
void Draw(IDirect3DDevice9*,IDirect3DSurface9*,Project,void*,const float view[9],const float head[3],
    const VRContextUI::Frame& frame,bool inventoryOnly,std::uint32_t pair,unsigned eye,unsigned nativeHud,
    const VRQuickInventory::Frame* ring=nullptr,const VRWristRing::Wrist* wrist=nullptr,const NativeInventoryMesh::Source* source=nullptr);
}
