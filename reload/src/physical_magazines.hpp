#pragma once
#include "native_magazine.hpp"
#include "reload_grip.hpp"
#include "reload_profiles.hpp"
#include "magazine_motion.hpp"
#include "../../src/elevator_transport.hpp"
#include "../../interaction/src/throw_motion.hpp"
#include "../../src/interaction_focus.hpp"
#include <cmath>
#include <algorithm>

// Game-thread journal. A model is prepared before the native ammo CAS; only
// its synchronous acknowledgement can transfer ammunition/model ownership.
namespace PhysicalMagazines {
struct Entry { NativeMagazine::Model model{}; int rounds=0; bool held=false,ejecting=false;
    bool paired=false,fromReserve=false,reusablePair=false;int banks[2]{};unsigned preferredSide=0;
    int capacity=0;bool replacement=false;MagazineMotion::Landing landing{};
    ThrowMotion::History motion{};ThrowMotion::RotationHistory rotation{};float units=100,step=.016f;std::uint64_t motionTick=0;
    std::uint64_t born=0,expiresAt=0;ReloadGame::Transform start{};ElevatorTransport::Carrier carrierOrigin{};unsigned motionCarrier=0;ReloadLogic::Vec3 extractionAxis{0,1,0};
};
class World {
public:
    static constexpr unsigned Capacity=64;
    struct Installed {std::uintptr_t player=0,weapon=0,scene=0;std::uint32_t ref=0;
        bool paired=false;unsigned side=0;int rounds=0;} installed[Capacity]{};
    int InstalledSlot(const ReloadGame::Context& c,bool empty=false)const{
        for(unsigned i=0;i<Capacity;++i)if(installed[i].ref==c.weaponRef&&installed[i].weapon==c.weapon&&
            installed[i].player==c.player&&installed[i].scene==NativeMagazine::SceneId())return int(i);
        if(empty){for(unsigned i=0;i<Capacity;++i)if(!installed[i].ref)return int(i);
            for(unsigned i=0;i<Capacity;++i)if(!installed[i].paired&&!installed[i].rounds)return int(i);}
        return -1;
    }
    bool RestoreInstalled(const ReloadGame::Context& c,ReloadLogic::Snapshot& snapshot)const{
        const int i=InstalledSlot(c);if(i<0)return false;
        snapshot.installedPaired=installed[i].paired;snapshot.parkedMagazineRounds=installed[i].rounds;snapshot.installedMagazineSide=installed[i].side;
        return true;
    }
    void ClearInstalled(){for(auto& e:installed)e={};}
    Entry entries[Capacity]{};
    MagazineMotion::ThrowConfig throwConfig{};
    ElevatorTransport::Motion carrier;
    NativeMagazine::Model pouch{};
    NativeMagazine::Model extraction{};
    NativeMagazine::Model seating{};ReloadGame::Transform seatFrom{};ReloadGrip::Vec3 seatAxis{};std::uint64_t seatBorn=0;
    unsigned failures=0;
    struct Pending {
        std::uint64_t command=0;int slot=-1;Entry next{};
        int installedSlot=-1;Installed installedNext{};
        bool remove=false,drop=false,dropPrepared=false,seat=false,takeExisting=false,assistedThrow=false;
        std::uintptr_t player=0;float velocity[3]{},angular[3]{},step=.016f;ReloadGame::Transform seatFrom{},floorFrom{};
        ReloadGrip::Vec3 seatAxis{};std::uint64_t seatBorn=0;
    } pending{};
    int Held() const {for(unsigned i=0;i<Capacity;++i)if(entries[i].held&&entries[i].model.ref)return int(i);return -1;}
    int Free() const {for(unsigned i=0;i<Capacity;++i)if(!entries[i].model.ref)return int(i);return -1;}
    void Refresh(){for(auto& e:entries)if(e.model.ref&&!NativeMagazine::Current(e.model))e={};
        if(pouch.ref&&!NativeMagazine::Current(pouch))pouch={};
        if(extraction.ref&&!NativeMagazine::Current(extraction))extraction={};
        if(seating.ref&&!NativeMagazine::Current(seating))seating={};}
    void LeaveWeapon(){
        const int held=Held();
        if(held>=0){
            auto& entry=entries[held];
            if(entry.fromReserve){NativeMagazine::Destroy(entry.model);entry={};}
            else{
                const float velocity[]{carrier.velocity[0]*carrier.units,carrier.velocity[1]*carrier.units,carrier.velocity[2]*carrier.units};
                NativeMagazine::Drop(entry.model,velocity);
                entry.held=false;
            }
        }
        if(pouch.ref)NativeMagazine::Destroy(pouch);if(extraction.ref)NativeMagazine::Destroy(extraction);if(seating.ref)NativeMagazine::Destroy(seating);}
    ReloadGame::Transform Seat(const ReloadGame::Transform& target,std::uint64_t now){
        if(!seating.ref||!target.valid)return {};
        const float t=now>=seatBorn?std::min(1.f,float(now-seatBorn)/160.f):0;
        const auto pose=ReloadGrip::SeatMagazine(target,seatFrom,seatAxis,t);
        const bool moved=NativeMagazine::Move(seating,pose);
        if(!moved)++failures;
        if(t>=1)NativeMagazine::Destroy(seating);
        return moved?pose:ReloadGame::Transform{};
    }
    void Extraction(const ReloadGame::Context& c,const ReloadGame::Transform& pose,bool visible){
        if(!visible){if(extraction.ref)NativeMagazine::Destroy(extraction);return;}
        if(!extraction.ref){if(!NativeMagazine::Create(c,pose,extraction,NativeMagazine::MeshSource::InstalledWeapon))++failures;}
        else if(!NativeMagazine::Move(extraction,pose))++failures;
    }
    void Pouch(const ReloadGame::Context& c,const ReloadGame::Transform& pose,bool visible){
        if(!visible){if(pouch.ref)NativeMagazine::Destroy(pouch);return;}
        if(!pouch.ref){if(!NativeMagazine::Create(c,pose,pouch,NativeMagazine::MeshSource::InstalledWeapon))++failures;}
        else if(!NativeMagazine::Move(pouch,pose))++failures;
    }
    void Advance(std::uint64_t now,float units){for(auto& e:entries){
        if(e.expiresAt&&now>=e.expiresAt){if(!e.model.ref||NativeMagazine::Destroy(e.model))e={};continue;}
        if(e.reusablePair&&now>=e.born+1100)e.reusablePair=false;
        if(!e.ejecting)continue;
        auto p=e.start;if(carrier.previous.ref&&e.carrierOrigin.ref==carrier.previous.ref)
            for(unsigned a=0;a<3;++a)p.position[a]+=carrier.previous.position[a]-e.carrierOrigin.position[a];
        const float t=std::min(1.f,float(now-e.born)/180.f);
        const float axis[]{e.extractionAxis.x,e.extractionAxis.y,e.extractionAxis.z};
        for(unsigned a=0;a<3;++a)p.position[a]-=axis[a]*(.09f*units)*t;
        if(!NativeMagazine::Move(e.model,p)){++failures;e.ejecting=false;continue;}
        if(t>=1){const float v[]{carrier.velocity[0]*units,(carrier.velocity[1]-.2f)*units,carrier.velocity[2]*units};if(!NativeMagazine::Drop(e.model,v))++failures;e.ejecting=false;}
    }}
    float Impacts(std::uint64_t now,float units,std::uint32_t heldScene=0){float hit=0;
        for(auto& e:entries){if(!e.model.ref)continue;ReloadGame::Transform p{};
            const bool active=e.model.ref!=heldScene&&!e.held&&!e.ejecting&&NativeMagazine::Pose(e.model,p);
            const auto impact=e.landing.Tick(now,p.position[1]/units,active);
            hit=std::max(hit,impact);
            if(impact>0)e.reusablePair=false;}
        return hit;
    }
    void ForgetScene(std::uint32_t ref){for(auto& e:entries)if(e.model.borrowed&&e.model.ref==ref)e={};}
    void TrackSceneDrop(const NativeMagazine::Model& model,int rounds){
        int slot=-1;for(unsigned i=0;i<Capacity;++i)if(entries[i].model.ref==model.ref){slot=int(i);break;}
        if(slot<0)slot=Free();if(slot>=0){entries[slot]={};entries[slot].model=model;entries[slot].rounds=entries[slot].capacity=rounds;}
    }
    int Nearest(ReloadLogic::Vec3 hand,float units,float radius,bool preferLoadedAtDistance=false,int weaponType=-1,
                const ReloadLogic::Vec3* forward=nullptr,bool reusableOnly=false) const {
        int best=-1;float distance=radius*radius,bestCenter=1e30f;
        float bestFocus=1e30f;
        for(unsigned i=0;i<Capacity;++i){const auto& e=entries[i];if(!e.model.ref||e.held||e.fromReserve||e.model.borrowed||
            (e.expiresAt&&!e.reusablePair)||(reusableOnly&&!e.reusablePair)||!ReloadProfiles::SameMagazine(e.model.weaponType,weaponType))continue;
            ReloadGame::Transform pose{};if(!NativeMagazine::Pose(e.model,pose))continue;float d=0;
            const float delta[]{hand.x-pose.position[0]/units,hand.y-pose.position[1]/units,hand.z-pose.position[2]/units};
            // Distance to the visible OBB surface, not the mesh's pivot.
            for(unsigned a=0;a<3;++a){const unsigned row=(2-a)*3;
                const float local=delta[0]*pose.basis[row]+delta[1]*pose.basis[row+1]+delta[2]*pose.basis[row+2];
                const float v=std::max(0.f,std::fabs(local)-e.model.halfExtents[a]/units);d+=v*v;}
            if(d>radius*radius)continue;
            // Catch a just-released clip without having to aim at its pivot.
            // Remote pickup still waits until it has left the receiver.
            if(e.ejecting&&d>.20f*.20f)continue;
            if(forward){const ReloadLogic::Vec3 p{pose.position[0]/units,pose.position[1]/units,pose.position[2]/units};
                const float focus=InteractionFocus::AmmoScore(hand,*forward,p,radius);
                if(focus>=0&&(focus<bestFocus||(focus==bestFocus&&(best<0||e.model.ref<entries[best].model.ref)))){bestFocus=focus;distance=d;best=int(i);}
                continue;}
            // Long-range test pickup should find the replacement, rather
            // than repeatedly selecting the nearby empty ejected clip.
            // Within physical hand reach retain ordinary nearest selection.
            const bool withinReach=d<=.3f*.3f,bestNear=best>=0&&distance<=.3f*.3f;
            const bool loaded=e.rounds>0,bestLoaded=best>=0&&entries[best].rounds>0;
            const float center=delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2];
            const bool priority=preferLoadedAtDistance&&best>=0&&
                (withinReach!=bestNear||(!withinReach&&!bestNear&&loaded!=bestLoaded));
            if(best<0||(priority?(withinReach!=bestNear?withinReach:loaded):
                d<distance-1e-8f||(std::fabs(d-distance)<=1e-8f&&(center<bestCenter-1e-8f||
                (std::fabs(center-bestCenter)<=1e-8f&&e.model.ref<entries[best].model.ref))))){distance=d;bestCenter=center;best=int(i);}}
        return best;
    }
    bool Prepare(const ReloadGame::Context& c,const ReloadLogic::Output& before,const ReloadLogic::Output& after,
                 const ReloadLogic::Input& input,const ReloadGame::Transform& hand,const ReloadGame::Transform& well,const ReloadGame::Transform* floor=nullptr,bool animateInsertion=false){
        if(!after.command.valid)return true;
        pending={};pending.command=after.command.id;pending.player=c.player;
        const bool eject=before.magInserted&&!after.magInserted;
        const bool take=!before.holdingMagazine&&after.holdingMagazine;
        const bool release=before.holdingMagazine&&!after.holdingMagazine;
        const bool spawn=after.command.floorMagazine;
        const bool cosmetic=after.command.cosmeticEjection;
        const int oldInstalled=InstalledSlot(c);
        const int parked=oldInstalled>=0?installed[oldInstalled].rounds:0;
        const bool paired=after.command.pairedTransaction;
        if(after.command.parkedBefore!=parked||after.command.parkedBefore!=(before.magInserted?before.otherBankRounds:0)||
           after.command.parkedAfter!=(after.magInserted?after.otherBankRounds:0)||
           after.command.parkedAfter<0||after.command.parkedAfter>c.capacity||
           (!paired&&(after.command.parkedBefore||after.command.parkedAfter))){pending={};++failures;return false;}
        if(paired){pending.installedSlot=InstalledSlot(c,true);if(pending.installedSlot<0){pending={};++failures;return false;}
            pending.installedNext={c.player,c.weapon,NativeMagazine::SceneId(),c.weaponRef,after.magInserted&&after.pairedMagazine,
                after.magInserted?after.magazineSide:0,after.command.parkedAfter};}
        if((cosmetic&&(!eject||release||(take&&(!before.pairedMagazine||before.magazineSide!=0||!after.heldFromReserve))))||
           after.command.ejectedRounds<0||after.command.ejectedRounds>1||
           (spawn&&(eject||take||release||after.command.floorRounds<0||after.command.floorRounds>c.capacity*(paired?2:1)))){pending={};return false;}
        if(take&&after.command.worldMagazine){
            pending.slot=int(after.command.worldMagazine)-1;
            if(pending.slot<0||pending.slot>=int(Capacity)){pending={};return false;}
            pending.next=entries[pending.slot];
            const bool reusable=pending.next.reusablePair;
            if(pending.next.held||pending.next.fromReserve||(pending.next.expiresAt&&!reusable)||reusable!=after.heldFromReserve||
               pending.next.paired!=after.heldPaired||(pending.next.paired&&
               pending.next.preferredSide!=after.heldSide)||
               (!reusable&&(pending.next.rounds!=after.heldMagRounds||(pending.next.paired&&
               (pending.next.banks[0]!=after.heldBanks[0]||pending.next.banks[1]!=after.heldBanks[1]))))||
               !NativeMagazine::Pose(pending.next.model,pending.floorFrom)||!NativeMagazine::Suspend(pending.next.model)){pending={};return false;}
            pending.takeExisting=true;pending.next.held=true;pending.next.ejecting=false;
            pending.next.landing={};pending.next.expiresAt=0;pending.next.reusablePair=false;
            if(reusable){
                pending.next.fromReserve=true;pending.next.rounds=after.heldMagRounds;
                pending.next.banks[1]=after.heldMagRounds;
            }
            for(unsigned a=0;a<3;++a)pending.velocity[a]=carrier.velocity[a]*carrier.units;
            if(!NativeMagazine::Move(pending.next.model,hand)){Commit(after.command.id,false);return false;}
        }else if(cosmetic&&!take){
            const int slot=Free();
            if(slot>=0&&NativeMagazine::Create(c,well,pending.next.model,NativeMagazine::MeshSource::InstalledWeapon)){
                if(NativeMagazine::PrepareDrop(pending.next.model)){
                    pending.slot=slot;pending.next.expiresAt=input.timeMs+3000;
                    pending.next.ejecting=true;pending.next.born=input.timeMs;pending.next.start=well;
                    pending.next.carrierOrigin=carrier.previous;pending.next.extractionAxis=input.magWell.forward;
                    pending.next.paired=before.pairedMagazine;
                    pending.next.reusablePair=before.pairedMagazine&&before.magazineSide==0;
                    pending.next.preferredSide=pending.next.reusablePair?1:0;
                }else NativeMagazine::Destroy(pending.next.model);
            }
        }else if(spawn||eject||take){
            const int slot=Free();if(slot<0){pending={};++failures;return false;}
            pending.slot=slot;pending.next.rounds=spawn?after.command.floorRounds:eject&&!cosmetic?before.magRounds+before.otherBankRounds:after.heldMagRounds;
            pending.next.paired=eject?before.pairedMagazine:after.heldPaired;
            pending.next.preferredSide=eject&&!cosmetic&&before.pairedMagazine?
                ReloadLogic::NextMagazineBank(before.magazineSide,before.otherBankRounds):after.heldSide;
            pending.next.fromReserve=take&&after.heldFromReserve;
            for(unsigned side=0;side<2;++side)pending.next.banks[side]=eject&&!cosmetic?before.magazineBanks[side]:after.heldBanks[side];
            if(pending.next.paired&&(pending.next.banks[0]<0||pending.next.banks[1]<0||
               pending.next.banks[0]>c.capacity||pending.next.banks[1]>c.capacity||
               pending.next.banks[0]+pending.next.banks[1]!=pending.next.rounds)){pending={};++failures;return false;}
            pending.next.carrierOrigin=carrier.previous;
            pending.next.capacity=c.capacity;pending.next.replacement=spawn||(!eject&&take);
            pending.next.held=!spawn&&after.holdingMagazine&&(!eject||!before.holdingMagazine);pending.drop=!pending.next.held;
            if(!NativeMagazine::Create(c,spawn&&floor?*floor:pending.next.held?hand:well,pending.next.model,NativeMagazine::MeshSource::InstalledWeapon)){
                pending={};++failures;return false;}
        }else if(release){
            pending.slot=Held();if(pending.slot<0){pending={};++failures;return false;}
            pending.next=entries[pending.slot];pending.next.held=false;
            const auto relative=MagazineMotion::Launch(pending.next.motion,double(input.timeMs)*.001,throwConfig);
            pending.assistedThrow=!ThrowMotion::GentleRelease(relative);
            const auto velocity=ThrowMotion::CarrierVelocity(relative,{carrier.velocity[0],carrier.velocity[1],carrier.velocity[2]},false);
            const auto angular=pending.next.rotation.Velocity(double(input.timeMs)*.001,hand.basis);
            pending.velocity[0]=velocity.x*pending.next.units;pending.velocity[1]=velocity.y*pending.next.units;pending.velocity[2]=velocity.z*pending.next.units;
            pending.angular[0]=angular.x;pending.angular[1]=angular.y;pending.angular[2]=angular.z;pending.step=pending.next.step;
            const bool inserted=!before.magInserted&&after.magInserted;
            const bool recoveredPair=pending.next.fromReserve&&pending.next.paired&&pending.next.preferredSide==1;
            pending.remove=inserted||after.command.stowMagazine||(pending.next.fromReserve&&!recoveredPair);
            pending.drop=!pending.remove;
            if(pending.drop&&recoveredPair){
                pending.next.fromReserve=false;pending.next.rounds=0;pending.next.banks[1]=0;
                pending.next.expiresAt=input.timeMs+3000;
            }
            if(inserted&&animateInsertion){
                pending.seat=true;pending.seatFrom=ReloadGrip::RelativeTo(well,hand);pending.seatBorn=input.timeMs;
                const ReloadGrip::Vec3 origin{well.position[0],well.position[1],well.position[2]};
                pending.seatAxis=ReloadGrip::Unit(ReloadGrip::LocalPosition(well,ReloadGrip::Add(origin,input.magWell.forward)));
            }
        }else if(after.command.worldMagazine&&after.command.worldDelta<=0){
            pending.slot=int(after.command.worldMagazine)-1;
            if(pending.slot<0||pending.slot>=int(Capacity)||entries[pending.slot].expiresAt||entries[pending.slot].rounds!=-after.command.worldDelta||
               !NativeMagazine::Current(entries[pending.slot].model)){pending={};return false;}
            pending.remove=true;
        }
        // Verify inventory/world accounting independently of the FSM proposal.
        int delta=0;
        if(!cosmetic&&(spawn||eject||take)&&!pending.takeExisting&&!pending.next.fromReserve)delta=pending.next.rounds;
        else if(pending.remove&&pending.slot>=0&&!entries[pending.slot].fromReserve)delta=-entries[pending.slot].rounds;
        delta+=after.command.ejectedRounds+after.command.parkedAfter-after.command.parkedBefore;
        if(delta!=after.command.worldDelta){Commit(after.command.id,false);++failures;return false;}
        if(pending.drop){
            if(spawn)for(unsigned a=0;a<3;++a)pending.velocity[a]=carrier.velocity[a]*carrier.units;
            if(!NativeMagazine::PrepareDrop(pending.next.model)){Commit(after.command.id,false);++failures;return false;}
            if(eject){pending.next.ejecting=true;pending.next.born=input.timeMs;pending.next.start=well;pending.next.extractionAxis=input.magWell.forward;}
            pending.dropPrepared=eject;
        }
        return true;
    }
    void Commit(std::uint64_t id,bool accepted){
        if(!pending.command||pending.command!=id)return;
        auto p=pending;pending={};
        if(!accepted){
            if(p.takeExisting){NativeMagazine::Move(p.next.model,p.floorFrom);if(!NativeMagazine::Drop(p.next.model,p.velocity))++failures;}
            else if(p.next.model.ref&&(p.slot<0||entries[p.slot].model.ref!=p.next.model.ref))NativeMagazine::Destroy(p.next.model);
            return;}
        if(p.installedSlot>=0)installed[p.installedSlot]=p.installedNext;
        if(p.slot<0)return;
        if(p.remove){
            if(p.seat){if(seating.ref)NativeMagazine::Destroy(seating);seating=entries[p.slot].model;seatFrom=p.seatFrom;seatAxis=p.seatAxis;seatBorn=p.seatBorn;}
            else NativeMagazine::Destroy(entries[p.slot].model);
            entries[p.slot]={};}
        else {
            if(entries[p.slot].model.ref&&entries[p.slot].model.ref!=p.next.model.ref)NativeMagazine::Destroy(entries[p.slot].model);
            entries[p.slot]=p.next;if(p.drop&&!p.dropPrepared){
                if(!NativeMagazine::DropMotion(entries[p.slot].model,p.velocity,p.angular,p.step))++failures;
                else if(p.assistedThrow)NativeMagazine::RegisterThrow(entries[p.slot].model,p.player);
            }
        }
    }
    void MoveHeld(const ReloadGame::Transform& hand,std::uint64_t now=0,float units=100){const int h=Held();if(h<0)return;auto& e=entries[h];
        if(!NativeMagazine::Suspend(e.model)||!NativeMagazine::Move(e.model,hand)){++failures;return;}
        if(now&&units>0){if(e.motionTick&&now>e.motionTick)e.step=std::clamp(float(now-e.motionTick)*.001f,.002f,.05f);
            if(e.motionCarrier!=carrier.previous.ref){e.motion.Reset();e.motionCarrier=carrier.previous.ref;}
            float relative[]{hand.position[0]/units,hand.position[1]/units,hand.position[2]/units};carrier.Relative(relative,units);
            e.units=units;e.motionTick=now;e.motion.Add(double(now)*.001,{relative[0],relative[1],relative[2]});
            e.rotation.Add(double(now)*.001,hand.basis,true);}
    }
    unsigned Count() const {unsigned n=0;for(const auto& e:entries)if(e.model.ref)++n;return n;}
};
}
