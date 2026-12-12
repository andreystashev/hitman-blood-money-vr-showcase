#pragma once
#include "vr_options.hpp"
#include <cstdint>
#include "camera_aim.hpp"
struct IDirect3DDevice9;
struct IDirect3DSurface9;

// Observe the original mouse-controlled firearm target and replace only the
// reticle's screen position. MinHook must be initialized before Install.
namespace AimUI {
using OptionsReader=VROptions::State(*)();
bool RegisterOptions(OptionsReader reader);
void RegisterTrackedReticles(bool (*active)());
void RegisterNativeReticleView(float (*view)(unsigned& renderPass));
using ProjectFn = bool (*)(const float* world, float* normalized, void* user);
struct Stats {
    unsigned long observed;
    unsigned long adjusted;
    unsigned long stale;
    unsigned long markerDraws[2]{};
    unsigned long markerProjectionRejected=0;
    unsigned long leftLaserDraws=0;
    unsigned long nativeLeftDraws=0;
};

// Validates this executable's two entry signatures before installing hooks.
// The callback writes three normalized UI coordinates; returning false keeps
// the original reticle position. No game state or aiming inputs are changed.
bool Install(std::uintptr_t exeBase, ProjectFn project, void* user);
bool RegisterTargets(CameraAim::ReadTargets read);
bool SecondaryPosition(float width,float height,float output[2]);
void DrawSecondary(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,void*);
Stats Snapshot();
} // namespace AimUI
