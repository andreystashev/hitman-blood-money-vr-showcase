#pragma once
#include "hostage_logic.hpp"
#include "../../src/captive_animation.hpp"
namespace NativeHostage {
bool Initialize(std::uintptr_t executable,const wchar_t* ini,float units);
void Tick(const HostageLogic::Frame&);
struct Stats {bool installed=false,enabled=false,nativeMode=false,nativeActive=false;HostageLogic::Stats grip{};
    unsigned candidates=0,beginSignals=0,endSignals=0,paths=0,poseStarted=0,poseMissing=0,queries=0,querySignals=0;
    unsigned scanned=0,actorRejected=0,poseRejected=0,rangeRejected=0,rearRejected=0,occluded=0;
    unsigned directMoves=0,blockedMoves=0;float gripGap=0;unsigned victimState=0;float victimHealth=0;
    unsigned peacefulReleases=0;HostageLogic::V nativeRoot{};
    unsigned npcFrames=0,restrainedFrames=0,releaseReactions=0,impactMessages=0,restrainedAnimations=0;
    unsigned blockedScriptMessages=0,skippedPairedIK=0,facingUpdates=0;
    float nearestMeters=-1;unsigned nearestRef=0;
    unsigned hintRef=0;int hintHand=-1;};
// Return hand bits 0/1, flag 4 for stationary hold, -1 inactive.
// Read-only final animation-stage gate; never author a pose for dead/released NPCs.
int VisualHand(std::uintptr_t model);
bool ContactFrame(std::uintptr_t player,float basis[9],float root[3],std::uintptr_t* model=nullptr);
bool BackContact(std::uintptr_t player,float point[3],float* wristYaw=nullptr);
bool UpperAnimation(std::uintptr_t model,std::uint32_t frame,CaptiveAnimation::Pose& pose);
Stats Snapshot();
}
