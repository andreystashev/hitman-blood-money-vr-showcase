#pragma once
#include <cstdint>
#include "camera_scope.hpp"
#include "camera_scope_transition.hpp"
#include "camera_bones.hpp"

namespace CameraPolicy {
struct Stats {
    bool installed=false,requested=false,firstPerson=false;
    int mode=-1;
    unsigned long updates=0,forced=0,blocked=0,restored=0,skipped=0;
};
// Called after the caller's supported-EXE SHA256 guard and MH_Initialize.
bool Install(std::uintptr_t exeBase);
// Keep requested while VR is enabled, including transient HUD lists/menus.
// Native readiness/menu/action guards decide when an engine transition is safe.
// All actual camera transitions happen on the game's camera update thread.
void SetVrEnabled(bool enabled);
// Keep the native full-body rendering strategy while VR supplies the eye pose.
void SetFullBody(bool enabled);
// The callback runs even when VR is disabled so its owned scope can close.
void SetScopeUpdate(CameraScope::Update update);
// Registration requires an installed setter; retry while the camera starts.
// Same-callback retries are idempotent. Null and competing callbacks fail.
bool RegisterScopeTransition(std::uint32_t version,CameraScopeTransition::Filter filter);
bool RegisterBoneRender(std::uint32_t version,CameraBones::Render render);
// Camera transforms read by an original mode transition must remain native.
bool NativeTransitionInProgress();
// Queue from controller/keyboard worker; execute on the owned native camera tick.
bool RequestRequiemWake();
Stats Snapshot();
}
