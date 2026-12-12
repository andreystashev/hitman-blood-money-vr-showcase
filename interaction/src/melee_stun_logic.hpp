#pragma once
#include "physical_melee_logic.hpp"
#include <array>

namespace MeleeStunLogic {
class ActiveClock {
    std::uint32_t previous=0,elapsed=0;bool running=false;
public:
    void Sample(std::uint32_t tick,bool active){
        const auto step=tick-previous;
        // No deadline advances while paused/untracked. A suspended game can
        // stop calling Tick entirely, so discard long gaps as well.
        if(active&&running&&step<=250)elapsed+=step;
        previous=tick;running=active;
    }
    std::uint32_t Now()const{return elapsed;}
};
struct Scene {
    std::uintptr_t player=0,root=0;std::uint64_t generation=0;
    bool operator==(const Scene& other)const{return player==other.player&&root==other.root&&generation==other.generation;}
};
struct Actor {
    std::uint32_t ref=0;std::uintptr_t object=0,model=0;
    bool operator==(const Actor& other)const{return ref==other.ref&&object==other.object&&model==other.model;}
};
struct Result {float percent=0;bool knockout=false,accepted=false,faceCover=false;};
inline float Points(PhysicalMeleeLogic::Family family,PhysicalMeleeLogic::Region region,float speed,float referenceSpeed){
    using F=PhysicalMeleeLogic::Family;using R=PhysicalMeleeLogic::Region;
    if((family!=F::Fist&&family!=F::GunButt)||region==R::Unknown||!std::isfinite(speed)||speed<=0||speed>12||
       !std::isfinite(referenceSpeed)||referenceSpeed<=0)return 0;
    if(region==R::Head||region==R::Face)return 100.f;
    const float weight=region==R::Torso?1.f:
        region==R::Leg?.8f:region==R::Arm?.7f:.5f;
    // The swing engine already checks intent, travel and minimum velocity.
    // Hit and Throw handle head contacts separately; body hits accumulate.
    return std::min(70.f,(16.f+20.f*std::clamp(speed/referenceSpeed,.25f,1.f))*weight*(family==F::GunButt?1.1f:1.f));
}
inline float ChipDamage(float health,float speed){
    if(!std::isfinite(health)||health<=1||!std::isfinite(speed)||speed<=0||speed>12)return 0;
    return std::min(std::clamp((speed-1.f)*.65f,1.f,3.f),health-1.f);
}
class Accumulation {
    struct Entry {Actor actor{};float percent=0;std::uint64_t used=0;std::uint32_t requestedTick=0;
        bool requested=false,unconscious=false,fallback=false,headReacted=false,fistHit=false;};
    Scene scene{};std::array<Entry,128> entries{};std::uint64_t serial=0;
    Result Add(Scene current,Actor actor,float points,bool frontalHead,bool fist,bool rear,bool count=true){
        if(!current.player||!current.root||!actor.ref||!actor.object||!actor.model||points<=0)return {};
        if(!(scene==current)){Reset();scene=current;}
        Entry* entry=nullptr;Entry* oldest=nullptr;
        for(auto& candidate:entries){
            if(candidate.actor.ref==actor.ref){
                entry=&candidate;if(!(candidate.actor==actor))candidate={};break;
            }
            if((!candidate.requested||candidate.unconscious)&&(!oldest||candidate.used<oldest->used))oldest=&candidate;
        }
        if(!entry){if(!oldest)return {};entry=oldest;*entry={};}
        if(entry->requested&&!entry->unconscious)return {entry->percent,false,false};
        // Native revival starts a new bout. Recenter and weapon/hand changes
        // do not reset an awake victim's accumulated progress.
        if(entry->unconscious)*entry={};
        entry->actor=actor;entry->used=++serial;
        const bool firstHead=frontalHead&&!entry->headReacted;
        const bool faceCover=firstHead||(fist&&!rear&&!entry->fistHit);
        if(count){
            if(firstHead)entry->percent=std::min(99.f,entry->percent+50.f);
            else entry->percent=std::min(100.f,entry->percent+points);
        }
        entry->headReacted|=frontalHead;
        entry->fistHit|=fist;
        const bool knockout=count&&entry->percent>=100.f;
        return {entry->percent,knockout,true,faceCover&&!knockout};
    }
public:
    void Reset(){scene={};entries={};serial=0;}
    Result Hit(Scene current,Actor actor,PhysicalMeleeLogic::Family family,PhysicalMeleeLogic::Region region,
               float speed,float referenceSpeed,bool rear=false,bool count=true){
        using F=PhysicalMeleeLogic::Family;using R=PhysicalMeleeLogic::Region;
        return Add(current,actor,Points(family,region,speed,referenceSpeed),
            (region==R::Head||region==R::Face)&&!rear,family==F::Fist,rear,count);
    }
    Result Throw(Scene current,Actor actor,PhysicalMeleeLogic::Region region,float speed,float referenceSpeed,bool heavy,bool rear){
        using R=PhysicalMeleeLogic::Region;
        const auto points=Points(PhysicalMeleeLogic::Family::GunButt,region,speed,referenceSpeed);
        const bool frontal=points>0&&(region==R::Head||region==R::Face)&&!heavy&&!rear;
        return Add(current,actor,points,frontal,false,rear);
    }
    void Requested(Actor actor,std::uint32_t tick){for(auto& entry:entries)if(entry.actor==actor){entry.requested=true;entry.requestedTick=tick;return;}}
    // Observe every populated receipt: an external/native knockout must also
    // end a partially accumulated bout. Never reset native witness state.
    template<class Reader> void Observe(Scene current,Reader state){
        if(!(scene==current)){Reset();scene=current;return;}
        for(auto& entry:entries)if(entry.used){
            const auto value=state(entry.actor);
            if(value==2||value==3)entry.unconscious=true;
            else if(value!=1)entry={}; // Dead/deleted/recycled actor.
        }
    }
    template<class Fallback> void CompleteOverdue(std::uint32_t tick,Fallback knockout){
        for(auto& entry:entries)if(entry.requested&&!entry.unconscious&&!entry.fallback&&tick-entry.requestedTick>=3000){
            entry.fallback=true; // One native fallback, never another hit/KO message.
            if(knockout(entry.actor))entry.unconscious=true;
        }
    }
    unsigned Pending()const{unsigned count=0;for(const auto& entry:entries)count+=entry.requested&&!entry.unconscious;return count;}
};
}
