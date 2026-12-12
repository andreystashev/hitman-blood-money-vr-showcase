#pragma once
#include <cstdint>
#include <cstddef>
#include "throw_witness_logic.hpp"

namespace NativeKnifeThrow {
// Verified x86 adapter. Native KnifeThrower retains collision, damage, sound
// and embedding; only its flight position comes from the measured VR release.
bool Install(std::uintptr_t executable);
// Disable to preserve vanilla throw perception. Configure before game-thread use.
void ConfigureWitnesses(bool enabled);
// Physical attacks use the same native interpreted perception as witnessed
// knife hits. Capture before damage/KO; dispatch afterwards, without any new
// damage event or direct edits to crime, disguise, witness or mission counters.
// Bystanders must see source and impact. Victims may recognize a nearby source
// after turning, during a short bounded window; a hit alone reveals no identity.
struct Assault {
    std::uintptr_t data=0,player=0,root=0,victim=0,model=0;
    unsigned playerRef=0,victimRef=0,disguise=0,count=0,thread=0,tick=0;
    float position[3]{};
    ThrowWitnessLogic::Observer observers[ThrowWitnessLogic::Capacity]{};
    bool consumed=false,victimSawSource=false;
};
bool CaptureAssault(std::uintptr_t player,unsigned playerRef,unsigned victimRef,
                    std::uintptr_t item,const float impact[3],Assault&);
unsigned DispatchAssault(Assault&);
// Game-thread clock, separate from damage: allows a hit reaction before an
// identified victim changes AI state. Pauses/scene/reference changes cancel it.
unsigned TickAssaults(std::uint32_t now);
bool Eligible(std::uintptr_t item);
bool InFlight(std::uint32_t ref, std::uintptr_t item);
// Exact VR-released instances only; receipts survive impact and pause, but
// are invalidated by scene changes, reference reuse or ownership changes.
bool Recoverable(std::uint32_t ref, std::uintptr_t item);
bool ReadRecoveryPose(std::uint32_t ref,std::uintptr_t item,float basis[9],float position[3]);
std::size_t RecoveryRefs(std::uint32_t* refs,std::size_t capacity);
bool PreparePickup(std::uint32_t ref, std::uintptr_t item);
// Snapshot the native ItemWatch subscribers before Slip/Drop can clear them.
// Call on the game thread while this exact item is still owned by the player.
void PrepareRelease(std::uintptr_t item,std::uint32_t ref,std::uintptr_t player,std::uint32_t playerRef);
void ResetRecovery();
bool Begin(std::uintptr_t item, std::uint32_t itemRef,
           std::uintptr_t player, std::uint32_t playerRef,
           const float velocity[3], float gravity, const float* releasePosition=nullptr);
struct Stats { unsigned long started=0, rejected=0, updates=0, caught=0;
    unsigned long attachments=0,deferredAttachments=0,recoveredAttachments=0,witnessSnapshots=0,witnessSignals=0;
    unsigned lastRecoveryFailure=0,lastWatcherCount=0;
    unsigned long perceptionWindows=0,perceptionObserved=0;
    unsigned lastPerceptionEvent=0;
    unsigned long flagBuilds=0,flagWindows=0,perceptionCalls=0;
    unsigned long throwQueryCalls=0,throwQueryNative=0,throwQueryPhysical=0;
    unsigned long eyewitnessReleases=0,eyewitnessCaptured=0,eyewitnessHits=0,eyewitnessConfirmed=0,eyewitnessSignals=0,eyewitnessOccluded=0;
    unsigned eyewitnessLastRef=0;
    unsigned long identityAccepted=0,identityRetries=0,identityUnconfirmed=0,identityUnavailable=0;
    unsigned identityLastVictim=0;
};
Stats Snapshot();
}
