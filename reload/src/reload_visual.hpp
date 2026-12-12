#pragma once
#include <windows.h>
#include <d3d9.h>
#include <cstdint>

namespace ReloadVisual {
// Engine basis rows are forward, up, right. FOV order is left/right/up/down.
// The render callback fills this from the camera's current frozen eye frame.
struct View {
    float basis[9]{}, position[3]{}, fov[4]{};
    std::uint32_t tick = 0, generation = 0, valid = 0;
};
struct Box {
    float center[3]{}, basis[9]{}, halfExtents[3]{};
    std::uint32_t color = 0xFF78808A, visible = 0;
    std::uint32_t cartridge = 0;
    std::uint32_t loaded = 1;
};
struct Hint {
    float center[3]{}, radius = 0;
    std::uint32_t color = 0xB060D8FF, visible = 0;
};
enum class Prompt : std::uint32_t {None, Eject, Take, Insert, Rack, NoReserve, Recover, ButtonInsert};
struct Label {float center[3]{};Prompt prompt=Prompt::None;std::uint32_t color=0xD0C9E6ED;};
struct AmmoLabel {float center[3]{};wchar_t text[96]{};std::uint32_t color=0xE0C9E6ED;};
struct VisualState {
    std::uint32_t tick = 0, enabled = 0, showHints = 0;
    Box magazine;
    Box pouchMagazine;
    Box detached[4]{};
    Box extraCartridge{};
    Box looseRounds[16]{};
    Box looseCasings[16]{};
    Box debrisOccluders[8]{}; // Invisible weapon/body/palm volumes; sampled for each rendered eye.
    Box slideGuide;
    Hint pouch, magazineWell, slide, holster;
    Hint pockets[2]{};AmmoLabel pocketLabels[2]{};
    Box sidePouches[2]{};
    Box outlines[4]{}; // held/extracting, receiver, floor pickup, belt source
    Hint feedTip;
    float guideFrom[3]{},guideTo[3]{};
    std::uint32_t guideVisible=0,guideColor=0x907FCFE8;
    Label labels[2]{};
    AmmoLabel ammoLabels[18]{}; // weapon totals + up to 16 physical magazines
};
using ReadState = bool (__cdecl*)(View*, VisualState*, void*);
struct Stats {
    bool installed;
    std::uint64_t endScenes, framesDrawn, magazinesDrawn, hintsDrawn;
    std::uint64_t skipped, staleFrames, errors;
    std::int32_t lastResult;
};
// Hooks only IDirect3DDevice9::EndScene (slot 42) on the supplied game device;
// calls for other devices pass through. No Reset/Present hooks.
// The callback executes on the render thread and must only read snapshots.
bool Install(IDirect3DDevice9* device, ReadState readState, void* user);
Stats Snapshot();
// Also exposed for a real-device render/state-restoration acceptance test.
// No native game methods are called. A managed font atlas is cached per device.
HRESULT Draw(IDirect3DDevice9* device, const View& view, const VisualState& state);
void SetCaptureDriven(bool enabled);
HRESULT DrawCapture(IDirect3DDevice9* device, IDirect3DSurface9* backbuffer,
                    const View& view, const VisualState& state);
}
