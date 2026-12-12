#pragma once
#include <windows.h>
#include <cstdint>
#include "hands_tracking.hpp"
#include "hands_game.hpp"

namespace HandsScope {
struct Stats {
    bool installed=false,enabled=false,owned=false,eligible=false,desired=false;
    float eyeDistanceMeters=0,alignmentDegrees=0;
    unsigned long entered=0,exited=0,rejected=0;
    const char* blockReason="not_started";
    unsigned long updates=0,contextRejected=0,eligibleTicks=0;
    int cameraMode=0;
    int stack[6]{};
    int weaponType=-1;unsigned hand=Hands::Right;bool capable=false;
};
// Requires the camera's native tick/render bridge and the supported EXE guard.
bool Install(std::uintptr_t executable,const wchar_t* configuration);
// Worker: publish poses and gates, never access game objects or change modes.
void PublishTracking(const Hands::TrackingFrame& frame,bool allowed,bool selectionAllowed=false);
// Animation thread: retain the untouched actor/body frame for render-only aim.
void PublishContext(const HandsGame::Context& context,const Hands::Pose& reference,
                    float unitsPerMeter,float headOffsetUp,float headOffsetForward,
                    const Hands::TrackingFrame* captured=nullptr,
                    const float* gunForward=nullptr,const float* gunUp=nullptr,bool supported=false,
                    const float* leftForward=nullptr,const float* leftUp=nullptr);
std::uint32_t ScopedRifleGeometry(std::uint32_t* item);
Stats Snapshot();
}
