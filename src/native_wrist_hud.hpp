#pragma once
#include "subtitle_layout.hpp"
#include "vr_context_ui_logic.hpp"

struct IDirect3DDevice9;

namespace NativeWristHud {
struct View {
    VRContextUI::Frame ui;
    VRContextUI::Hint reloadHint;
    VRContextUI::Hint ringHint;
    int ringWeaponType=-1;
    std::uint32_t ringSerial=0;
    VRContextUILogic::StereoHudView projection;
    float right[3]{}, up[3]{}, actionAnchor[3]{};
    bool actionAnchorValid=false;
    unsigned frame = 0,eye = 0;
    bool wristHud=false,weaponAmmo = true,actionPrompt = true;
};
using ReadView = bool (*)(View&);
using ReadSubtitlePlacement = SubtitleLayout::Placement (*)();

bool Install(std::uintptr_t executable, ReadView read, ReadSubtitlePlacement subtitles);
bool MenuTextAvailable();
// Bits identify native widgets actually submitted for this render pass.
enum Drawn : unsigned { Vitals = 1, LeftWeapon = 2, RightWeapon = 4, Menu = 8,
                        LeftWeaponAmmo = 16, RightWeaponAmmo = 32, ActionPrompt = 64, QuickPrompt = 128, Subtitles = 256 };
unsigned Submitted(unsigned frame);
bool ContextPlaced(unsigned frame);
void DrawWheelCaption(IDirect3DDevice9*,std::uint32_t serial,std::uint32_t ref,float x,float y);
void ResetWheelCaption();
void RetireWidgetTextures(unsigned frame);
}
