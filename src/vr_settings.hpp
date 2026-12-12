#pragma once
#include "vr_options.hpp"
#include "vr_modifiers.hpp"
#include <windows.h>
struct IDirect3DDevice9;struct IDirect3DSurface9;
namespace VRSettings {
void Initialize(const wchar_t* folder);
VROptions::State Snapshot();
std::uint32_t ModifierMask();
bool SetModifier(VRModifiers::Index option,bool value);
bool Command(std::uint32_t commands);
void Tick(); // Serializes controller/keyboard commands and INI writes.
bool ConsumeRecenter();
void Draw(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer);
}
