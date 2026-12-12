#pragma once
#include "interaction_game.hpp"
#include "../../hands/src/hands_tracking.hpp"
#include "../../hands/src/hands_game.hpp"
namespace PhysicalMelee {
bool Initialize(std::uintptr_t exe,const wchar_t* ini,float units);
bool Handles(int type);
unsigned Disarm(const InteractionGame::Context&,bool allowed,const bool (&grip)[2],const bool (&available)[2]);
// Game-thread, exact unowned flight receipt. Local points are in metres.
struct FlightShape {float axis[2][3]{};bool extended=false;float side[2][3]{};};
FlightShape ThrownShape(std::uintptr_t object);
bool ThrownContact(const InteractionGame::Context&,std::uint32_t ref,std::uintptr_t object,bool geometry,
                   const InteractionGame::Transform& from,const InteractionGame::Transform& to,float seconds,const FlightShape&);
void Capture(const HandsGame::Context&,std::uint32_t calibration,const std::uint32_t (&refs)[2],
             const HandsMath::Transform (&poses)[2]);
bool WallTip(std::uintptr_t player,std::uint64_t scene,unsigned hand,std::uint32_t ref,std::uintptr_t object,
             std::uint32_t now,const float wristBasis[9],float offset[3]);
void Tick(const InteractionGame::Context&,const Hands::TrackingFrame&,const Hands::Pose& neutral,
          bool allowed,const bool (&grip)[2],const bool (&valid)[2]);
struct Stats {
    bool installed=false,enabled=false;
    bool stunAudioAsset=false;
    unsigned impactAudioAssets=0;
    bool punchesEnabled=false,gunButtEnabled=false;
    unsigned long frames=0,shapes=0,shapeRejected=0,casts=0,swings=0,hits=0,blocked=0,rejected=0;
    unsigned long renderSamples=0,renderRejected=0;
    unsigned long corpseHits=0,audioPlayed=0;
    unsigned long compactReactions=0;
    unsigned long flinchStarts=0,flinchFailures=0;
    unsigned long assaultHits=0,assaultSignals=0;
    unsigned long stunHits=0,stunKnockoutRequests=0,stunKnockoutFallbacks=0;
    unsigned stunPending=0;float stunPercent=0;
    float lastCorpseImpulse=0;
    unsigned lastContactRef=0,lastContactTable=0;
    unsigned lastPart=0,lastActor=0;int lastType=-1;
    float lastSpeed=0,lastDamage=0,healthBefore=0,healthAfter=0;
};
bool FaceReactionPose(std::uintptr_t model,CaptiveAnimation::Overlay& overlay);
Stats Snapshot();
}
