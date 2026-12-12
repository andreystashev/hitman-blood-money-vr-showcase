#pragma once
#include "weapon_grip_bridge.hpp"
struct IDirect3DDevice9;struct IDirect3DSurface9;
namespace GripEditorUI {
using Project=bool (*)(const float*,float*,void*);
void Draw(IDirect3DDevice9*,IDirect3DSurface9*,Project,void*,const float viewBasis[9],const float headPosition[3]);
}
