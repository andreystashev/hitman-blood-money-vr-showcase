#include "reload_logic.hpp"
#include "reload_grip.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace ReloadLogic {
namespace {
Vec3 Add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 Sub(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 Scale(Vec3 a,float scale){return {a.x*scale,a.y*scale,a.z*scale};}
float Dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 Cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
bool Finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
Vec3 Unit(Vec3 v){const float n=std::sqrt(Dot(v,v));return n>0?Scale(v,1/n):Vec3{};}
bool ValidPose(const Pose& p){
    return Finite(p.position)&&Finite(p.forward)&&Finite(p.up)&&
        Dot(p.forward,p.forward)>0.5f&&Dot(p.forward,p.forward)<1.5f&&
        Dot(p.up,p.up)>0.5f&&Dot(p.up,p.up)<1.5f&&
        std::fabs(Dot(Unit(p.forward),Unit(p.up)))<0.1f;
}
Vec3 LocalPoint(const Pose& p,Vec3 offset){
    return Add(p.position,Add(Scale(Unit(Cross(p.up,p.forward)),offset.x),
        Add(Scale(Unit(p.up),offset.y),Scale(Unit(p.forward),offset.z))));
}
Vec3 LocalVector(const Pose& p,Vec3 vector){
    return {Dot(vector,Unit(Cross(p.up,p.forward))),Dot(vector,Unit(p.up)),Dot(vector,Unit(p.forward))};
}
bool Near(Vec3 a,Vec3 b,float radius){return Dot(Sub(a,b),Sub(a,b))<=radius*radius;}
bool Usable(const Snapshot& s){
    return s.valid&&s.supported&&s.generation&&s.weaponId&&(!s.shellLoading||s.mechanism==Mechanism::Internal)&&s.capacity>0&&
        s.capacity<10000&&s.nativeCount>=0&&s.nativeCount<=s.capacity+
            (s.mechanism==Mechanism::Magazine&&s.chambered?1:0)&&
        s.reserve>=0&&s.reserve<std::numeric_limits<int>::max()-s.capacity;
}
bool Same(const Snapshot& s,const AmmoCommand& c,bool after){
    return s.nativeCount==(after?c.count:c.expectedCount)&&
        s.reserve==(after?c.reserve:c.expectedReserve)&&
        s.chambered==(after?c.chamber:c.expectedChamber);
}
bool BodyPouchContact(const Input& input,const Config& config,bool respectBlocks=true){
    if(!config.bodyPouches||(respectBlocks&&input.supplyBlocked))return false;
    if(config.pockets.enabled)
        return PocketZones::Contact(StorageFrame(input),StoragePoint(input),PocketZones::Supply(config.pockets))>=0;
    return Near(input.offhand.position,LocalPoint(input.head,config.pouchOffset),config.pouchRadius);
}
float BeltDrop(float height){
    return height>=.50f&&height<=2.4f?std::clamp(.72f,height-1.04f,height-.35f):.72f;
}
}

Vec3 SupplyCenter(const Input& input,const Config& config){
    if(config.beltAmmoSupply)return Add(input.head.position,{0,-BeltDrop(input.eyeAboveFloor),0});
    return LocalPoint(input.head,config.pouchOffset);
}

void BeltHeading::Observe(float headYaw,Vec3 head,Vec3 wrist,Input& input,const Config& config,std::uint64_t now){
    if(!std::isfinite(headYaw)||!Finite(head)||!Finite(wrist)){*this={};return;}
    const auto relative=Sub(wrist,head);
    const auto radius=std::hypot(relative.x,relative.z);
    const bool approaching=relative.y<=-BeltDrop(head.y)+.29f&&relative.y>=-BeltDrop(head.y)-.33f&&radius<=.68f;
    if(!tick||now-tick>200||!approaching){
        origin=head;yaw=headYaw;height=head.y;contactAt=0;
    }
    tick=now;
    const auto delta=Sub(wrist,origin);
    const float cosine=std::cos(yaw),sine=std::sin(yaw);
    input.eyeAboveFloor=height;
    input.supplyRelative={cosine*delta.x-sine*delta.z,delta.y,sine*delta.x+cosine*delta.z};
    input.supplyRelativeValid=true;
    if(!input.prioritySupply){contactAt=0;return;}
    if(InventorySupplyZone(input,config)==SupplyZone::Belt){contact=wrist;contactAt=now;}
    input.beltContactHeld=contactAt&&now-contactAt<=150&&Near(wrist,contact,.10f);
}

SupplyZone InventorySupplyZone(const Input& input,const Config& config){
    if(!input.supplyRelativeValid||!Finite(input.supplyRelative))return SupplyZone::None;
    if(input.prioritySupply&&input.beltContactHeld)return SupplyZone::Belt;
    // Distance and height come from the same tracking sample, independent
    // of game yaw. Direction excludes the space in front of the player.
    const auto delta=input.supplyRelative;
    const float radius=std::hypot(delta.x,delta.z);
    const auto band=[&](float drop,float center,float width,float height){
        const float radial=(radius-center)/width;
        const float vertical=(delta.y+drop)/height;
        return radial*radial+vertical*vertical<=1;
    };
    const auto beltSide=[wide=input.prioritySupply](Vec3 relative){
        const auto side=std::fabs(relative.x),depth=std::fabs(relative.z);
        return side>=(wide?.16f:.18f)&&depth<=(wide?.24f:.20f)&&depth<=side*(wide?.95f:.82f);
    };
    // A reaching arm can turn the upper body away from the controller. Give
    // the measured side of the headset the same access as the belt frame.
    const bool wide=input.prioritySupply;
    if(config.beltAmmoSupply&&band(BeltDrop(input.eyeAboveFloor),.30f,wide?.21f:.16f,wide?.19f:.14f)&&
       (beltSide(delta)||(input.beltSupplyRelativeValid&&beltSide(input.beltSupplyRelative))))return SupplyZone::Belt;
    return SupplyZone::None;
}

bool PriorityBeltSupply(const Snapshot& weapon,const Output* current,const Config& config,bool detachable){
    if(!TrackedInventory(config)||!weapon.supported||!weapon.gameplay||weapon.reserve<=0)return false;
    const bool readCurrent=current&&current->valid;
    if(detachable)return !weapon.magazinePresent||(readCurrent&&!current->magInserted);
    if(weapon.nativeCount>=weapon.capacity)return false;

    const bool open=readCurrent&&current->actionOpen;
    if(weapon.shellLoading)return open||(config.tubeLoading&&!weapon.chambered);
    return weapon.mechanism==Mechanism::Revolver&&open;
}

bool SupplyContact(const Input& input,const Config& config,bool respectBlocks){
    if(!input.trackingValid||(respectBlocks&&input.supplyBlocked))return false;
    if(TrackedInventory(config))return InventorySupplyZone(input,config)!=SupplyZone::None;
    return ValidPose(input.head)&&ValidPose(input.offhand)&&BodyPouchContact(input,config,respectBlocks);
}

bool SlideContact(const Input& input,const Config& config){
    if(Dot(input.slideOutward,input.slideOutward)>.5f){
        if(!ValidPose(input.slideGrip))return false;
        const auto outward=Unit(input.slideOutward);
        const auto reaches=[&](Vec3 hand){
            if(!Finite(hand))return false;
            const auto delta=Sub(hand,input.slideGrip.position);
            const float side=Dot(delta,outward);
            const float back=Dot(delta,input.slideGrip.forward);
            const float height=Dot(delta,input.slideGrip.up);
            const bool wide=config.wideSideHandle;
            // Reach above the receiver or from the authored side. Even the
            // wider sniper grip stops at the receiver before the fore-end.
            const float sideLimit=wide&&height>.024f?-.055f:wide?-.043f:-.035f;
            if(side<sideLimit||back<(wide?-.075f:-.055f)||back>(wide?.135f:.10f))return false;
            const float lateral=side/(wide?.145f:.105f);
            const float longitudinal=(back-.018f)/(wide?.119f:.085f),vertical=(height-.016f)/(wide?.119f:.082f);
            return lateral*lateral+longitudinal*longitudinal+vertical*vertical<=1.f;
        };
        return reaches(SlideHand(input,config))||reaches(input.offhand.position);
    }
    if(config.topSlide){
        if(!ValidPose(input.slideGrip))return false;
        const auto reaches=[&](Vec3 hand){
            if(!Finite(hand))return false;
            const auto delta=Sub(hand,input.slideGrip.position);
            auto contact=LocalVector(input.slideGrip,delta);
            if(contact.y<-.05f||contact.z<-.075f)return false;
            if(input.triggerGripValid&&contact.y<-.012f&&
               Near(hand,input.triggerGrip,.09f)&&Dot(Sub(hand,input.triggerGrip),Sub(hand,input.triggerGrip))<Dot(delta,delta))return false;
            contact.x/=.152f;
            contact.y=(contact.y-.018f)/.116f;
            contact.z=(contact.z-.012f)/.130f;
            return Dot(contact,contact)<=1.f;
        };
        return reaches(SlideHand(input,config))||reaches(input.offhand.position);
    }
    if(config.rearChargingHandle){
        if(!ValidPose(input.slideGrip))return false;
        // The rear handle is reachable from either side. Extend its contact
        // behind the receiver, while keeping the trigger and foregrip clear.
        const auto reaches=[&](Vec3 hand){
            if(!Finite(hand))return false;
            auto contact=LocalVector(input.slideGrip,Sub(hand,input.slideGrip.position));
            contact.z=(contact.z-.025f)/.105f;
            contact.y=(contact.y-.015f)/.075f;
            contact.x/=.095f;
            return Dot(contact,contact)<=1;
        };
        return reaches(SlideHand(input,config))||reaches(input.offhand.position);
    }
    auto hand=SlideHand(input,config);
    auto slide=Sub(hand,input.slideGrip.position);
    if(config.chargingHandle){
        const auto palm=Sub(input.offhand.position,input.slideGrip.position);
        if(Dot(palm,palm)<Dot(slide,slide)){hand=input.offhand.position;slide=palm;}
    }
    const float slideDistance=Dot(slide,slide);
    if(slideDistance>config.slideRadius*config.slideRadius)return false;
    // The old spherical slide zone extended down to the trigger. Leave a
    // squeeze there to the other hand, including when the gun is tilted.
    if(config.trackedSlideGrip&&input.triggerGripValid){
        const auto trigger=Sub(hand,input.triggerGrip);
        const float triggerDistance=Dot(trigger,trigger);
        if(triggerDistance<=.12f*.12f&&triggerDistance<=slideDistance)return false;
    }
    return true;
}

Engine::Engine(const Config& config):config_(config){
    const auto positive=[](float v){return std::isfinite(v)&&v>0&&v<10;};
    if(!Finite(config_.pouchOffset)||!Finite(config_.magazineTipOffset)||!Finite(config_.magazineGripOffset)||
        !std::isfinite(config_.magazineGripPitchDegrees)||!std::isfinite(config_.magazineGripRollDegrees)||
        !positive(config_.pouchRadius)||!positive(config_.wellEnterRadius)||
        !positive(config_.wellExitRadius)||config_.wellExitRadius<config_.wellEnterRadius||
        !positive(config_.insertionDistance)||!positive(config_.insertionSnapRadius)||!positive(config_.slideRadius)||
        !positive(config_.slidePullDistance)||!std::isfinite(config_.insertionAngleDegrees)||
        config_.insertionAngleDegrees<0||config_.insertionAngleDegrees>85||!config_.maxFrameAgeMs)
        config_=Config{};
}

void Engine::Reset(){
    sim_={};beforeCommand_={};observed_={};pending_={};
    initialized_=armed_=gripWasDown_=releaseWasPressed_=awaitingObservation_=false;
    gestureConsumed_=false;supplyHoldArmed_=false;supplyHoldSince_=0;slidePauseSince_=magazinePauseSince_=0;
    chargingGripAt_=0;
    pickedMagazine_=0;
    floorSpawnRounds_=-1;ejectedRounds_=0;testGrantedRounds_=0;stowMagazine_=false;
    lastFrame_=0;
    // Command and debug IDs survive resets: a held debug key or late native
    // acknowledgement must never perform a second transition on a new weapon.
}
void Engine::Initialize(const Snapshot& snapshot){
    Reset();initialized_=true;observed_=snapshot;
    sim_.chamber=snapshot.chambered&&snapshot.nativeCount>0?1:0;
    sim_.mag=snapshot.nativeCount-(snapshot.mechanism==Mechanism::Revolver?0:sim_.chamber);
    sim_.paired=config_.physicalMagazines&&snapshot.mechanism==Mechanism::Magazine&&snapshot.pairedMagazine&&snapshot.installedPaired;
    if(sim_.paired){
        if(snapshot.parkedMagazineRounds<0||snapshot.parkedMagazineRounds>snapshot.capacity||snapshot.installedMagazineSide>1){Reset();return;}
        sim_.otherBank=snapshot.parkedMagazineRounds;sim_.activeBank=snapshot.installedMagazineSide;
    }
    sim_.reserve=snapshot.reserve;
    if(config_.physicalMagazines)sim_.inserted=snapshot.magazinePresent;
    // Some native weapons report a ready flag separately from ammunition. An
    // impossible capacity+1 without chamber is rejected rather than truncated.
    if(sim_.mag>snapshot.capacity){Reset();return;}
}
void Engine::CancelGesture(){
    if(sim_.held&&!config_.physicalMagazines)sim_.reserve+=sim_.heldRounds;
    sim_.held=false;sim_.heldRounds=0;sim_.inserting=false;sim_.snapSince=0;sim_.captureNeedsPull=false;sim_.latched=false;
    sim_.heldPaired=sim_.heldFromReserve=false;sim_.heldBanks[0]=sim_.heldBanks[1]=0;sim_.heldSide=0;
    sim_.autoMagazinePending=sim_.autoMagazineAttached=false;
    sim_.buttonInsertPending=false;
    sim_.slideHeld=sim_.pulled=sim_.returned=sim_.extracting=false;
}
bool Engine::Eject(){
    if(observed_.shellLoading){
        if(sim_.loadingOpen||sim_.held||sim_.slideHeld)return false;
        sim_.loadingOpen=true;return true;
    }
    if(observed_.mechanism==Mechanism::Internal)return false;
    if(!sim_.inserted||(sim_.held&&!config_.physicalMagazines)||sim_.slideHeld)return false;
    // Opening a cylinder retains all live rounds; there is no detachable
    // magazine or separate chamber to refund. Spent cases are not live ammo.
    if(observed_.mechanism==Mechanism::Revolver){sim_.inserted=false;sim_.chamber=0;return true;}
    const bool refund=!config_.physicalMagazines||config_.refundEjectedMagazines;
    if(refund&&sim_.reserve+MagazineTotal()>10000)return false;
    if(refund)sim_.reserve+=MagazineTotal();
    sim_.mag=0;sim_.inserted=false;sim_.extracting=false;sim_.snapSince=0;sim_.captureNeedsPull=false;
    sim_.paired=false;sim_.otherBank=0;sim_.activeBank=0;
    sim_.autoMagazinePending=config_.physicalMagazines&&config_.testAutoMagazine;
    return true;
}
bool Engine::CanCatchMagazine() const{
    return config_.physicalMagazines&&observed_.mechanism==Mechanism::Magazine&&
        (!config_.refundEjectedMagazines||(sim_.paired&&sim_.activeBank==0));
}
void Engine::HoldEjectedMagazine(const Simulation& ejected){
    sim_.held=true;sim_.autoMagazinePending=false;sim_.heldPaired=ejected.paired;
    sim_.heldFromReserve=config_.refundEjectedMagazines;
    if(sim_.heldFromReserve){
        sim_.heldSide=1;sim_.heldRounds=std::min(observed_.capacity,sim_.reserve);
        sim_.heldBanks[1]=sim_.heldRounds;
    }else{
        sim_.heldRounds=ejected.mag+ejected.otherBank;
        sim_.heldBanks[ejected.activeBank]=ejected.mag;
        sim_.heldBanks[1-ejected.activeBank]=ejected.otherBank;
        sim_.heldSide=ejected.paired?NextMagazineBank(ejected.activeBank,ejected.otherBank):0;
    }
}
bool Engine::TakeMagazine(){
    if(!CanTake())return false;
    // Two rounds fit the hand. Use the remaining cylinder or tube capacity
    // so the final empty slot can always be filled with a single round.
    const bool pair=config_.physicalMagazines&&observed_.pairedMagazine&&observed_.mechanism==Mechanism::Magazine;
    sim_.heldRounds=observed_.mechanism==Mechanism::Magazine?
        std::min(observed_.capacity*(pair&&!config_.refundEjectedMagazines?2:1),sim_.reserve):1;
    if(config_.physicalMagazines&&(observed_.mechanism==Mechanism::Revolver||
       (observed_.shellLoading&&config_.tubeLoading)))
        sim_.heldRounds=std::min({2,observed_.capacity-Loaded(),sim_.reserve});
    sim_.heldFromReserve=config_.physicalMagazines&&config_.refundEjectedMagazines&&observed_.mechanism==Mechanism::Magazine;
    if(!sim_.heldFromReserve)sim_.reserve-=sim_.heldRounds;
    sim_.held=true;sim_.inserting=false;sim_.snapSince=0;sim_.captureNeedsPull=false;
    sim_.heldPaired=config_.physicalMagazines&&observed_.pairedMagazine&&observed_.mechanism==Mechanism::Magazine;
    sim_.heldBanks[0]=std::min(sim_.heldRounds,observed_.capacity);
    sim_.heldBanks[1]=sim_.heldRounds-sim_.heldBanks[0];sim_.heldSide=0;
    sim_.autoMagazinePending=sim_.autoMagazineAttached=false;
    return true;
}
bool Engine::InsertMagazine(){
    if(!sim_.held||(sim_.heldRounds<=0&&!config_.physicalMagazines))return false;
    if(observed_.mechanism!=Mechanism::Magazine){
        if((observed_.mechanism==Mechanism::Revolver&&sim_.inserted)||
           (observed_.shellLoading&&!config_.tubeLoading&&!sim_.loadingOpen))return false;
        const int rounds=std::min(sim_.heldRounds,observed_.capacity-Loaded());
        if(rounds<=0)return false;
        sim_.mag+=rounds;sim_.heldRounds-=rounds;sim_.heldBanks[0]=sim_.heldRounds;
        sim_.held=sim_.heldRounds>0;sim_.inserting=false;sim_.latched=false;sim_.snapSince=0;return true;
    }
    if(sim_.inserted||sim_.heldRounds>observed_.capacity*(sim_.heldPaired?2:1))return false;
    if(sim_.heldFromReserve){
        const int rounds=std::min(sim_.heldPaired?observed_.capacity:sim_.heldRounds,sim_.reserve);
        if(!rounds)return false;
        sim_.heldRounds=rounds;
        sim_.heldBanks[sim_.heldSide]=rounds;
        sim_.reserve-=rounds;
    }
    sim_.paired=sim_.heldPaired;sim_.activeBank=sim_.paired?sim_.heldSide:0;
    sim_.mag=sim_.paired?sim_.heldBanks[sim_.activeBank]:sim_.heldRounds;
    sim_.otherBank=sim_.paired?sim_.heldBanks[1-sim_.activeBank]:0;
    sim_.heldRounds=0;sim_.held=false;sim_.captureNeedsPull=false;
    sim_.heldPaired=sim_.heldFromReserve=false;sim_.heldBanks[0]=sim_.heldBanks[1]=0;sim_.heldSide=0;
    sim_.inserted=true;sim_.inserting=false;sim_.latched=false;sim_.snapSince=0;sim_.autoMagazinePending=sim_.autoMagazineAttached=false;return true;
}
bool Engine::Rack(){
    if(!CanCycle())return false;
    if(config_.physicalMagazines&&observed_.mechanism==Mechanism::Magazine){
        if(sim_.inserted&&!sim_.chamber&&sim_.mag>0){--sim_.mag;sim_.chamber=1;}
        sim_.slideHeld=sim_.pulled=sim_.returned=false;sim_.slideTravel=0;return true;
    }
    if(observed_.mechanism==Mechanism::Revolver){sim_.chamber=1;sim_.slideHeld=sim_.pulled=false;return true;}
    if(observed_.mechanism==Mechanism::Internal&&config_.rackLoadedInternal&&sim_.chamber){
        sim_.slideHeld=sim_.pulled=sim_.returned=false;sim_.slideTravel=0;return true;
    }
    if(sim_.mag>0){--sim_.mag;sim_.chamber=1;}else sim_.chamber=0;
    sim_.slideHeld=sim_.pulled=sim_.returned=false;sim_.slideTravel=0;return true;
}
bool Engine::PullSlide(){
    if(!CanCycle()&&!(sim_.slideHeld&&observed_.mechanism==Mechanism::Revolver&&!sim_.inserted))return false;
    if(!sim_.pulled&&config_.physicalMagazines&&sim_.chamber&&
        (observed_.mechanism==Mechanism::Magazine||(observed_.mechanism==Mechanism::Internal&&config_.rackLoadedInternal))){
        sim_.chamber=0;++ejectedRounds_;
    }
    sim_.slideHeld=true;sim_.pulled=true;sim_.slideTravel=config_.slidePullDistance;return true;
}

int Engine::MagazineTotal()const{return sim_.mag+sim_.otherBank;}
int Engine::Loaded()const{
    return observed_.mechanism==Mechanism::Revolver?sim_.mag:
        sim_.chamber+(sim_.inserted?sim_.mag:0);
}
bool Engine::ReadyFlag()const{
    if(observed_.shellLoading&&sim_.loadingOpen)return false;
    return observed_.mechanism==Mechanism::Revolver?
        sim_.inserted&&sim_.mag>0&&(!observed_.manualCycle||sim_.chamber>0):sim_.chamber>0;
}
bool Engine::ChargingApproach(std::uint64_t now)const{
    return chargingGripAt_&&now-chargingGripAt_<=250;
}
bool Engine::CanTake()const{
    if(config_.physicalMagazines&&config_.testFloorMagazine&&!config_.pockets.enabled&&!TrackedInventory(config_))return false;
    if(sim_.held||sim_.slideHeld||sim_.reserve<=0)return false;
    if(observed_.mechanism==Mechanism::Magazine)return !sim_.inserted||(config_.physicalMagazines&&(config_.pockets.enabled||TrackedInventory(config_)));
    return (!observed_.shellLoading||config_.tubeLoading||sim_.loadingOpen)&&Loaded()<observed_.capacity&&
        (observed_.mechanism==Mechanism::Internal||!sim_.inserted);
}
bool Engine::CanCycle()const{
    if(observed_.shellLoading)return false; // The closed shotgun retains its support grip.
    if(config_.physicalMagazines&&observed_.mechanism==Mechanism::Magazine)return !sim_.held&&(!config_.reloadSlidePriority||!sim_.chamber||sim_.slideHeld);
    if(observed_.mechanism==Mechanism::Internal&&config_.rackLoadedInternal)return !sim_.held;
    if(observed_.mechanism==Mechanism::Internal&&observed_.manualCycle)return sim_.inserted&&!sim_.chamber&&!sim_.held;
    return (observed_.mechanism!=Mechanism::Revolver||observed_.manualCycle)&&
        sim_.inserted&&!sim_.chamber&&sim_.mag>0&&!sim_.held;
}
bool Engine::CloseAction(){
    if(observed_.shellLoading){
        if(!sim_.loadingOpen||sim_.held||sim_.slideHeld)return false;
        sim_.loadingOpen=false;
        if(!sim_.chamber&&sim_.mag>0){--sim_.mag;sim_.chamber=1;}
        return true;
    }
    if(observed_.mechanism!=Mechanism::Revolver||sim_.inserted||sim_.held)return false;
    sim_.inserted=true;sim_.slideHeld=sim_.pulled=false;return true;
}

void Engine::Reconcile(const Snapshot& snapshot){
    const int expected=Loaded();
    if(snapshot.capacity!=observed_.capacity||snapshot.mechanism!=observed_.mechanism||
        snapshot.manualCycle!=observed_.manualCycle||snapshot.shellLoading!=observed_.shellLoading||
        snapshot.pairedMagazine!=observed_.pairedMagazine||snapshot.nativeCount>expected){
        Initialize(snapshot);return;
    }
    // Each externally observed count decrease is ammunition consumed by the
    // native firing path. Feed from the magazine only when it is inserted.
    int consumed=expected-snapshot.nativeCount;
    if(snapshot.mechanism==Mechanism::Revolver){
        sim_.mag=snapshot.nativeCount;
        if(snapshot.manualCycle)sim_.chamber=sim_.inserted&&snapshot.chambered&&snapshot.nativeCount>0?1:0;
        else sim_.chamber=0;
        consumed=0;
    }
    while(consumed-->0){
        if(sim_.chamber)--sim_.chamber;
        else if(sim_.inserted&&sim_.mag>0)--sim_.mag;
        if((!snapshot.manualCycle||snapshot.shellLoading)&&!sim_.chamber&&sim_.inserted&&sim_.mag>0){--sim_.mag;sim_.chamber=1;}
    }
    // Pickup/spending can change the shared reserve while a magazine is held.
    // Free rounds absorb spending first, then the outstanding reservation.
    const int nativeReserve=sim_.reserve+(!config_.physicalMagazines&&sim_.held?sim_.heldRounds:0);
    const int delta=snapshot.reserve-nativeReserve;
    if(delta>=0)sim_.reserve+=delta;
    else {
        int spend=-delta;const int free=std::min(spend,sim_.reserve);
        sim_.reserve-=free;spend-=free;
        if(spend&&sim_.held){sim_.heldRounds-=std::min(spend,sim_.heldRounds);
            if(!sim_.heldRounds){sim_.held=false;sim_.inserting=false;}}
    }
    // The engine's ready flag may be temporarily false during cycling. Preserve
    // total count while reflecting that state; never synthesize extra rounds.
    if(snapshot.shellLoading){
        // A native pump gun clears its ready flag after each shot. Feeding an
        // already counted tube shell changes readiness only, never ammunition.
        // The authored opening temporarily clears readiness without ejecting
        // an unspent shell or destroying the remembered chamber contents.
        if(!sim_.loadingOpen&&!sim_.chamber&&sim_.mag>0){--sim_.mag;sim_.chamber=1;}
    }else if(snapshot.mechanism!=Mechanism::Revolver&&snapshot.nativeCount>0&&snapshot.chambered!=(sim_.chamber!=0)){
        if(snapshot.chambered&&sim_.inserted&&sim_.mag>0){--sim_.mag;sim_.chamber=1;}
        else if(!snapshot.chambered&&sim_.chamber&&sim_.inserted){++sim_.mag;sim_.chamber=0;}
    }
    observed_=snapshot;
}

void Engine::CommandIfNeeded(const Simulation& before,const Snapshot& snapshot){
    const int count=Loaded();
    const int reserve=sim_.reserve+(!config_.physicalMagazines&&sim_.held?sim_.heldRounds:0);
    const bool modelTransition=config_.physicalMagazines&&
        (before.inserted!=sim_.inserted||before.held!=sim_.held||before.reserve!=sim_.reserve||pickedMagazine_||floorSpawnRounds_>=0||ejectedRounds_);
    if(count==snapshot.nativeCount&&reserve==snapshot.reserve&&
        ReadyFlag()==snapshot.chambered&&!modelTransition)return;
    pending_={};pending_.valid=true;pending_.id=nextCommand_++;
    if(!nextCommand_)++nextCommand_;
    pending_.generation=snapshot.generation;pending_.weaponId=snapshot.weaponId;
    pending_.expectedCount=snapshot.nativeCount;pending_.expectedReserve=snapshot.reserve;
    pending_.expectedChamber=snapshot.chambered;
    pending_.count=count;pending_.reserve=reserve;pending_.chamber=ReadyFlag();
    pending_.pairedTransaction=config_.physicalMagazines&&(observed_.pairedMagazine||before.paired||before.heldPaired||sim_.paired||sim_.heldPaired);
    pending_.parkedBefore=before.inserted?before.otherBank:0;pending_.parkedAfter=sim_.inserted?sim_.otherBank:0;
    if(config_.physicalMagazines)pending_.worldDelta=snapshot.nativeCount+snapshot.reserve+testGrantedRounds_-count-reserve;
    pending_.testGrantedRounds=testGrantedRounds_;
    pending_.worldMagazine=pickedMagazine_;pending_.stowMagazine=stowMagazine_;
    pending_.floorMagazine=floorSpawnRounds_>=0;pending_.floorRounds=std::max(0,floorSpawnRounds_);pending_.ejectedRounds=ejectedRounds_;
    pending_.cosmeticEjection=config_.refundEjectedMagazines&&observed_.mechanism==Mechanism::Magazine&&before.inserted&&!sim_.inserted;
    beforeCommand_=before;
}

bool Engine::Acknowledge(std::uint64_t id,bool accepted){
    if(!pending_.valid||pending_.id!=id)return false;
    pending_.valid=false;
    if(accepted){awaitingObservation_=true;}
    else {sim_=beforeCommand_;awaitingObservation_=false;armed_=false;gestureConsumed_=false;}
    return true;
}

Output Engine::Result(const Input& input,bool paused)const{
    Output out{};out.valid=initialized_;out.paused=paused;out.armed=armed_;
    if(!initialized_)return out;
    out.magInserted=sim_.inserted;out.holdingMagazine=sim_.held;out.slidePulled=sim_.pulled;
    out.magazineLatched=sim_.latched;out.chargingApproach=ChargingApproach(input.timeMs);
    out.magCapacity=observed_.capacity;
    out.slideTravel=sim_.slideHeld?sim_.slideTravel:0;
    out.autoMagazinePending=sim_.autoMagazinePending;out.autoMagazineAttached=sim_.held&&sim_.autoMagazineAttached;
    out.magRounds=sim_.mag;out.otherBankRounds=sim_.otherBank;out.chamberRounds=observed_.mechanism==Mechanism::Revolver?0:sim_.chamber;
    out.pairedMagazine=sim_.paired;out.magazineSide=sim_.activeBank;
    out.magazineBanks[sim_.activeBank]=sim_.mag;out.magazineBanks[1-sim_.activeBank]=sim_.otherBank;
    out.heldPaired=sim_.heldPaired;out.heldFromReserve=sim_.heldFromReserve;out.heldSide=sim_.heldSide;
    out.heldBanks[0]=sim_.heldBanks[0];out.heldBanks[1]=sim_.heldBanks[1];
    out.reserve=sim_.reserve;out.heldMagRounds=sim_.heldRounds;
    out.mechanism=observed_.mechanism;out.shellLoading=observed_.shellLoading;
    out.actionOpen=observed_.shellLoading?sim_.loadingOpen:observed_.mechanism==Mechanism::Revolver&&!sim_.inserted;
    out.canTakeAmmo=CanTake();out.canCycle=CanCycle();
    out.canCloseAction=out.actionOpen&&!sim_.held&&!sim_.slideHeld;
    out.nativeCountWanted=Loaded();
    out.nativeReserveWanted=sim_.reserve+(!config_.physicalMagazines&&sim_.held?sim_.heldRounds:0);
    out.fireAllowed=!paused&&(input.debugMode||armed_)&&!pending_.valid&&!awaitingObservation_&&ReadyFlag()&&!sim_.slideHeld;
    if(ValidPose(input.head))out.pouchCenter=SupplyCenter(input,config_);
    out.magazineTip=ReloadGrip::Magazine(input.magazineHandValid?input.magazineHand:input.offhand,config_);
    auto tipOffset=input.magazineTipOverride&&Finite(input.magazineTipOffset)?input.magazineTipOffset:config_.magazineTipOffset;
    if(sim_.heldPaired&&sim_.heldSide==1&&input.alternateMagazineTipValid&&Finite(input.alternateMagazineTipOffset))
        tipOffset=input.alternateMagazineTipOffset;
    if(ValidPose(input.offhand))out.magazineTip.position=LocalPoint(out.magazineTip,tipOffset);
    out.state=sim_.extracting?State::RemovingMagazine:sim_.slideHeld?State::HoldingSlide:sim_.inserting?State::InsertingMagazine:
        sim_.held?State::HoldingMagazine:!sim_.inserted?State::MagazineOut:
        sim_.chamber?State::Ready:State::NeedsChamber;
    if(observed_.mechanism!=Mechanism::Magazine){
        out.state=sim_.slideHeld?(out.actionOpen?State::HoldingCylinder:State::HoldingSlide):sim_.inserting?State::InsertingRound:
            sim_.held?State::HoldingRound:out.actionOpen?State::CylinderOpen:
            ReadyFlag()?State::Ready:State::NeedsChamber;
    }
    if(input.cartridgeContactValid&&Finite(input.cartridgeContact)&&observed_.mechanism!=Mechanism::Magazine)
        out.magazineTip.position=input.cartridgeContact;
    if(sim_.latched)out.magazineTip=input.magWell;
    out.command=pending_;return out;
}

Output Engine::Tick(const Snapshot& snapshot,const Input& input){
    if(!Usable(snapshot)){Reset();return Result(input,true);}
    if(!initialized_||snapshot.generation!=observed_.generation||snapshot.weaponId!=observed_.weaponId)
        Initialize(snapshot);
    if(!initialized_)return Result(input,true);
    if(pending_.valid)return Result(input,true);
    if(awaitingObservation_){
        // Commands are acknowledged synchronously, but a cached pre-command
        // snapshot must not look like an external refill on the following tick.
        if(Same(snapshot,pending_,false)&&!Same(snapshot,pending_,true))return Result(input,true);
        awaitingObservation_=false;
    }
    Reconcile(snapshot);
    if(!initialized_)return Result(input,true);
    const bool debug=input.debugMode&&input.debugAction!=DebugAction::None&&
        input.debugCommandId&&input.debugCommandId!=lastDebugId_;
    const bool poses=input.trackingValid&&input.frameId&&input.poseAgeMs<=config_.maxFrameAgeMs&&
        ValidPose(input.head)&&ValidPose(input.offhand)&&ValidPose(input.magWell)&&ValidPose(input.slideGrip)&&
        (!input.magazineHandValid||ValidPose(input.magazineHand));
    const bool buttonControl=config_.physicalMagazines&&config_.testButtonInsert&&input.testButtonsValid&&
        (input.testInsertPressed||sim_.buttonInsertPending);
    const Simulation before=sim_;
    pickedMagazine_=0;
    floorSpawnRounds_=-1;ejectedRounds_=0;testGrantedRounds_=0;stowMagazine_=false;
    if(!debug&&snapshot.gameplay&&input.confirmedGripUp&&sim_.held&&!sim_.autoMagazineAttached&&(!poses||!armed_)){
        // A fresh Grip release is still real when the wrist cannot be solved.
        // Drop at the last valid pose and discard unconfirmed well contact.
        CancelGesture();armed_=gripWasDown_=false;gestureConsumed_=false;
        CommandIfNeeded(before,snapshot);return Result(input,true);
    }
    // A detachable magazine release can actuate at the receiver even when
    // the free hand has no pose. Catching it still requires a solved grip.
    if(snapshot.gameplay&&input.receiverButton&&input.magReleasePressed&&(!poses||!armed_)&&
       snapshot.mechanism==Mechanism::Magazine&&!snapshot.shellLoading&&sim_.inserted){
        if(Eject()){
            CommandIfNeeded(before,snapshot);
            return Result(input,false);
        }
    }
    const bool paused=!snapshot.gameplay||(!input.debugMode&&!poses&&!buttonControl);
    if(paused){
        if(snapshot.gameplay&&sim_.latched&&input.allowMagazinePoseGap){
            if(!magazinePauseSince_)magazinePauseSince_=input.timeMs;
            if(input.timeMs-magazinePauseSince_<=120)return Result(input,true);
        }
        magazinePauseSince_=0;
        // The native update which ejects a live pistol round can briefly
        // suppress the solved hand. A fully pulled slide still belongs to
        // the same fresh controller until we observe its grip release.
        const bool gripBeforeFullPull=config_.chargingHandle||config_.topSlide||config_.wideSideHandle;
        if(config_.trackedSlideGrip&&sim_.slideHeld&&(sim_.pulled||gripBeforeFullPull)&&
           (!gripBeforeFullPull||snapshot.gameplay)&&input.allowSlidePoseGap){
            if(!slidePauseSince_)slidePauseSince_=input.timeMs;
            if(input.timeMs-slidePauseSince_<=120){
                if(config_.chargingHandle&&input.confirmedGripUp&&!sim_.slideRequiresButton){
                    if(!sim_.pulled||!Rack()){sim_.slideHeld=sim_.pulled=sim_.returned=false;sim_.slideTravel=0;}
                    armed_=gripWasDown_=false;chargingGripAt_=0;
                    CommandIfNeeded(before,snapshot);
                }
                return Result(input,true);
            }
        }
        if(snapshot.gameplay&&input.allowSlidePoseGap&&!input.confirmedGripUp&&ChargingApproach(input.timeMs))
            return Result(input,true);
        slidePauseSince_=0;
        supplyHoldArmed_=false;
        chargingGripAt_=0;
        supplyWasDown_=input.supplyConfirm;
        armed_=false;gripWasDown_=false;releaseWasPressed_=false;
        // A tracking gap must never preserve completed motion and turn a
        // release after reconnect into a successful insertion or cycle.
        sim_.inserting=false;sim_.latched=false;sim_.snapSince=0;sim_.slideHeld=false;sim_.pulled=false;sim_.returned=false;sim_.extracting=false;sim_.slideTravel=0;
        sim_.buttonInsertPending=false;
        // Cancel is safe during pause: a held magazine was not deducted from
        // native reserve yet. Other offline commands still require gameplay.
        if(debug&&input.debugAction==DebugAction::Cancel&&!config_.physicalMagazines){lastDebugId_=input.debugCommandId;CancelGesture();}
        return Result(input,true);
    }
    slidePauseSince_=magazinePauseSince_=0;
    if(buttonControl){
        if(input.testInsertPressed&&!sim_.inserted)sim_.buttonInsertPending=true;
        if(sim_.buttonInsertPending){
            if(sim_.inserted)sim_.buttonInsertPending=false;
            else if(sim_.held){if(InsertMagazine())sim_.buttonInsertPending=false;}
            else if(config_.testFloorMagazine)sim_.buttonInsertPending=false;
            else sim_.autoMagazinePending=true;
        }
    }else if(debug){
        lastDebugId_=input.debugCommandId;
        switch(input.debugAction){
            case DebugAction::Eject:
                if((observed_.shellLoading&&sim_.loadingOpen)||(observed_.mechanism==Mechanism::Revolver&&!sim_.inserted))CloseAction();else Eject();break;
            case DebugAction::TakeMagazine:TakeMagazine();break;
            case DebugAction::InsertMagazine:InsertMagazine();break;
            case DebugAction::PullSlide:
                if(PullSlide())sim_.returned=true;break;
            case DebugAction::ReleaseSlide:if(sim_.slideHeld&&sim_.pulled)Rack();break;
            case DebugAction::Cancel:CancelGesture();break;
            case DebugAction::CloseAction:CloseAction();break;
            default:break;
        }
    }else if(poses&&input.frameId!=lastFrame_){
        lastFrame_=input.frameId;
        if(!armed_&&input.gripEdgesValid&&input.gripPressed&&input.gripDown&&!input.magReleasePressed)
            armed_=true; // The adapter already observed neutral on this weapon.
        if(!armed_){
            supplyWasDown_=input.supplyConfirm;
            if(!input.gripDown&&!input.magReleasePressed){armed_=true;gripWasDown_=false;releaseWasPressed_=false;gestureConsumed_=false;}
            else if(sim_.held&&input.gripDown&&input.gripEdgesValid&&!input.gripPressed&&!input.magReleasePressed){
                armed_=gripWasDown_=gestureConsumed_=true;releaseWasPressed_=false;
            }
            return Result(input,!armed_);
        }
        const bool gripPress=input.gripDown&&!gripWasDown_;
        const bool freshPress=gripPress&&(!input.gripEdgesValid||input.gripPressed);
        if(!input.gripDown)chargingGripAt_=0;
        else if((config_.chargingHandle||config_.topSlide||Dot(input.slideOutward,input.slideOutward)>.5f)&&freshPress)
            chargingGripAt_=input.timeMs;
        // A squeeze begun just ahead of contact can capture the charging
        // handle on approach. A long held grip cannot start a new stroke.
        const bool chargePress=freshPress||ChargingApproach(input.timeMs);
        const bool release=!input.gripDown&&gripWasDown_;
        // Store the already held ammunition, wherever the hand is. This is a
        // normal acknowledged inventory/world transaction, never a new pickup
        // or a release gesture. Store also cancels an attached receiver preview.
        if(config_.physicalMagazines&&input.ammoStorePressed&&sim_.held){
            const int refund=sim_.heldFromReserve?0:sim_.heldRounds;
            if(sim_.reserve+refund<=10000){
                sim_.reserve+=refund;stowMagazine_=true;CancelGesture();
                gestureConsumed_=input.gripDown;
            }
            gripWasDown_=input.gripDown;releaseWasPressed_=input.magReleasePressed;
            CommandIfNeeded(before,snapshot);return Result(input,false);
        }
        const bool eject=input.magReleasePressed&&!releaseWasPressed_;
        const bool atSupply=SupplyContact(input,config_);
        const bool trackedInventory=TrackedInventory(config_);
        const bool atBodyPouch=trackedInventory?BodyPouchContact(input,config_):atSupply;
        const bool supplyConfirmed=input.supplyConfirm&&!supplyWasDown_;
        supplyWasDown_=input.supplyConfirm;
        const bool takeFromPouch=!config_.supplyConfirmation||supplyConfirmed;
        gripWasDown_=input.gripDown;releaseWasPressed_=input.magReleasePressed;
        if(!input.gripDown)gestureConsumed_=false;
        const Vec3 magazinePoint=input.magazineContactValid?input.magazineContact:input.magWell.position;
        const Vec3 slideHand=SlideHand(input,config_);
        const bool atSlide=SlideContact(input,config_);
        const float magazineRadius=input.magazineContactValid?.065f:config_.wellEnterRadius;
        const bool atMagazine=Near(input.offhand.position,magazinePoint,magazineRadius);
        const bool mode=MechanismAvailable(config_.holdMechanismMode,input.mechanismMode,sim_.chamber!=0,sim_.slideHeld);
        const bool slideWanted=mode&&CanCycle()&&(!config_.reloadSlidePriority||!sim_.chamber||sim_.slideHeld);
        if(eject&&!(config_.pockets.confirmation&&atBodyPouch&&input.gripDown)){
            if((observed_.shellLoading&&sim_.loadingOpen)||(observed_.mechanism==Mechanism::Revolver&&!sim_.inserted))CloseAction();
            else{
                const bool catchOld=CanCatchMagazine()&&input.gripDown&&
                    Near(input.offhand.position,magazinePoint,config_.magazineCatchRadius)&&!sim_.held&&!sim_.slideHeld;
                if(Eject()&&catchOld){HoldEjectedMagazine(before);
                    sim_.captureNeedsPull=true;sim_.captureStart=LocalVector(input.magWell,Sub(input.offhand.position,input.magWell.position));gestureConsumed_=true;}
            }
        }
        if(config_.physicalMagazines&&(!config_.refundEjectedMagazines||config_.testFloorMagazine||input.worldReusablePair)&&
           !sim_.autoMagazinePending&&input.gripDown&&!gestureConsumed_&&input.worldMagazine&&!sim_.held&&!sim_.slideHeld&&
           !(atSupply&&(config_.pockets.enabled||(trackedInventory&&CanTake())))&&
           !(config_.gripInstalledMagazine&&sim_.inserted&&atMagazine&&
             input.worldMagazineDistance*input.worldMagazineDistance>=Dot(Sub(input.offhand.position,input.magWell.position),Sub(input.offhand.position,input.magWell.position)))&&
           !(slideWanted&&atSlide&&input.worldMagazineDistance>.20f)&&
           input.worldRounds>=0&&input.worldRounds<=10000&&(!input.worldReusablePair||input.worldPaired)&&(!input.worldPaired||
               (observed_.pairedMagazine&&input.worldSide<=1&&input.worldBanks[0]>=0&&input.worldBanks[1]>=0&&
                input.worldBanks[0]<=observed_.capacity&&input.worldBanks[1]<=observed_.capacity&&
                input.worldBanks[0]+input.worldBanks[1]==input.worldRounds))){
            sim_.held=true;sim_.heldRounds=input.worldRounds;sim_.autoMagazineAttached=false;pickedMagazine_=input.worldMagazine;
            sim_.heldPaired=input.worldPaired;sim_.heldBanks[0]=input.worldPaired?input.worldBanks[0]:input.worldRounds;
            sim_.heldBanks[1]=input.worldPaired?input.worldBanks[1]:0;sim_.heldSide=input.worldPaired?input.worldSide:0;
            if(input.worldReusablePair){
                sim_.heldFromReserve=true;sim_.heldSide=1;sim_.heldRounds=std::min(observed_.capacity,sim_.reserve);
                sim_.heldBanks[0]=0;sim_.heldBanks[1]=sim_.heldRounds;
            }
            gestureConsumed_=true;
        }
        // Supply can be reached with a held grip. The moving action requires
        // its own squeeze at the contact and will keep it until released.
        if(input.gripDown&&!sim_.slideHeld&&!gestureConsumed_){
            const auto ds=Sub(slideHand,input.slideGrip.position),dw=Sub(input.offhand.position,magazinePoint);
            const bool preferSlide=chargePress&&slideWanted&&atSlide&&
                (!sim_.inserted||!atMagazine||Dot(ds,ds)<Dot(dw,dw));
            if(!trackedInventory&&config_.pockets.enabled&&CanTake()&&atSupply){if(takeFromPouch){TakeMagazine();gestureConsumed_=true;}}
            else if(config_.gripInstalledMagazine&&config_.physicalMagazines&&sim_.inserted&&!sim_.held&&
               !preferSlide&&
               atMagazine){
                if(!sim_.extracting){sim_.extracting=true;
                    sim_.insertionStart=Dot(Sub(input.offhand.position,input.magWell.position),Unit(input.magWell.forward));}
            }
            else if(!trackedInventory&&CanTake()&&atSupply){if(takeFromPouch)TakeMagazine();}
            else if((slideWanted||(observed_.mechanism==Mechanism::Revolver&&!sim_.inserted&&!sim_.held))&&
                chargePress&&atSlide){
                sim_.slideHeld=true;sim_.pulled=false;
                gestureConsumed_=true;
                sim_.slideRequiresButton=config_.holdMechanismMode&&input.mechanismMode&&(!config_.chargingHandle||sim_.chamber);
                chargingGripAt_=0;
                sim_.returned=false;sim_.slideTravel=0;
                sim_.slideStart=LocalVector(input.slideGrip,Sub(slideHand,input.slideGrip.position));
            }
        }
        // A deliberate fresh grip in free space supplies a magazine without
        // depending on the body anchor. Existing world, pouch and mechanism
        // interactions take priority; tracking gaps require a new gesture.
        const bool inventoryHold=trackedInventory&&atSupply;
        const bool freeHold=!trackedInventory&&config_.holdGripForMagazine&&observed_.mechanism==Mechanism::Magazine&&
            !sim_.inserted&&!atSupply&&!atSlide;
        const bool holdEligible=(inventoryHold||freeHold)&&CanTake()&&!input.supplyBlocked&&!input.worldMagazine&&!gestureConsumed_&&!sim_.extracting&&!eject;
        if(!input.gripDown||!holdEligible)supplyHoldArmed_=false;
        else {
            if(!supplyHoldArmed_&&(inventoryHold||gripPress)){supplyHoldArmed_=true;supplyHoldSince_=input.timeMs;}
            const bool contactReady=supplyHoldArmed_&&input.timeMs-supplyHoldSince_>=(inventoryHold?(input.prioritySupply?35u:80u):400u);
            if((inventoryHold&&freshPress)||contactReady){
                if(TakeMagazine())gestureConsumed_=true;
                supplyHoldArmed_=false;
            }
        }
        if(sim_.extracting){
            const Vec3 delta=Sub(input.offhand.position,input.magWell.position),axis=Unit(input.magWell.forward);
            const float along=Dot(delta,axis);const Vec3 side=Sub(delta,Scale(axis,along));
            if(!input.gripDown||Dot(side,side)>config_.wellExitRadius*config_.wellExitRadius)sim_.extracting=false;
            else if(sim_.insertionStart-along>=config_.insertionDistance){
                const bool catchOld=!config_.testAutoMagazine&&CanCatchMagazine();
                if(Eject()){if(catchOld)HoldEjectedMagazine(before);gestureConsumed_=true;}
            }
        }
        if(sim_.held&&!eject){
            if(sim_.latched){
                if(!input.gripDown){
                    if(!InsertMagazine()||sim_.held)CancelGesture();
                    gestureConsumed_=false;
                }
            }else{
            const auto captureDelta=Sub(LocalVector(input.magWell,Sub(input.offhand.position,input.magWell.position)),sim_.captureStart);
            if(sim_.captureNeedsPull&&Dot(captureDelta,captureDelta)>.025f*.025f)sim_.captureNeedsPull=false;
            const bool receiverEmpty=observed_.mechanism!=Mechanism::Magazine||!sim_.inserted;
            const bool holding=receiverEmpty&&(input.gripDown||sim_.autoMagazineAttached||
                (release&&config_.guidedMagazineInsertion))&&!sim_.captureNeedsPull;
            const auto magazineGrip=ReloadGrip::Magazine(input.magazineHandValid?input.magazineHand:input.offhand,config_);
            Vec3 tip=LocalPoint(magazineGrip,input.magazineTipOverride&&Finite(input.magazineTipOffset)?input.magazineTipOffset:config_.magazineTipOffset);
            if(sim_.heldPaired&&sim_.heldSide==1&&input.alternateMagazineTipValid&&Finite(input.alternateMagazineTipOffset))
                tip=LocalPoint(magazineGrip,input.alternateMagazineTipOffset);
            if(input.cartridgeContactValid&&Finite(input.cartridgeContact)&&observed_.mechanism!=Mechanism::Magazine)
                tip=input.cartridgeContact;
            const Vec3 axis=Unit(input.magWell.forward);
            Vec3 delta=Sub(tip,input.magWell.position);
            bool controllerContact=false;
            if(config_.guidedMagazineInsertion&&(observed_.mechanism==Mechanism::Magazine||config_.tubeLoading||input.cartridgeContactValid)&&input.dockControllerValid&&
               Dot(delta,delta)<=.33f*.33f){
                const auto controller=Add(delta,input.dockControllerOffset);
                if(Dot(controller,controller)<Dot(delta,delta)){
                    delta=controller;controllerContact=Dot(controller,controller)<=.08f*.08f;
                }
            }
            const float along=Dot(delta,axis);
            const Vec3 perpendicular=Sub(delta,Scale(axis,along));
            const float angle=config_.physicalMagazines&&config_.guidedMagazineInsertion?config_.guidedInsertionAngleDegrees:config_.insertionAngleDegrees;
            const float cosine=std::cos(angle*3.14159265358979323846f/180.0f);
            // Individual shells/rounds are guided into the port by position; requiring
            // a magazine-like thumb orientation makes tube loading inaccessible.
            const bool aligned=observed_.mechanism!=Mechanism::Magazine||Dot(Unit(magazineGrip.forward),axis)>=cosine||
                (controllerContact&&Dot(input.dockControllerForward,input.dockControllerForward)>.5f&&
                 Dot(Unit(input.dockControllerForward),axis)>=cosine);
            // Native magazines can snap only with their marked feed tip at
            // the receiver. A short steady hold avoids a frame-rate dependent
            // extra push through the weapon mesh after contact.
            const bool contact=config_.guidedMagazineInsertion?
                std::fabs(along)<=config_.insertionSnapRadius&&Dot(perpendicular,perpendicular)<=config_.wellEnterRadius*config_.wellEnterRadius:
                Near(tip,input.magWell.position,config_.insertionSnapRadius);
            const bool atReceiver=config_.physicalMagazines&&holding&&aligned&&contact;
            if(!atReceiver)sim_.snapSince=0;
            else if(!sim_.snapSince)sim_.snapSince=input.timeMs;
            const bool snap=atReceiver&&input.timeMs>=sim_.snapSince&&(input.timeMs-sim_.snapSince>=config_.insertionSnapMs||(release&&config_.guidedMagazineInsertion));
            if(!sim_.inserting&&holding&&aligned&&(contact||Near(tip,input.magWell.position,config_.wellEnterRadius))){
                sim_.inserting=true;sim_.insertionStart=along;
            }
            if(sim_.inserting){
                if(!aligned||Dot(perpendicular,perpendicular)>config_.wellExitRadius*config_.wellExitRadius||
                    std::fabs(along)>config_.wellExitRadius){sim_.inserting=false;}
                else if((!config_.requireSeatedMagazine&&along-sim_.insertionStart>=config_.insertionDistance)||snap){
                    if(config_.releaseToSeat){
                        sim_.latched=true;
                        if(release&&InsertMagazine())gestureConsumed_=false;
                    }else if(InsertMagazine())gestureConsumed_=input.gripDown;
                }
            }
            if(release&&sim_.held&&!sim_.autoMagazineAttached){
                const int refund=sim_.heldFromReserve?0:sim_.heldRounds;
                if(config_.physicalMagazines&&!config_.pockets.sharedPouch&&!config_.pockets.confirmation&&atBodyPouch&&(!config_.confirmMagazineStow||input.supplyConfirm)&&sim_.reserve+refund<=10000){
                    sim_.reserve+=refund;stowMagazine_=true;
                }
                CancelGesture();
            }
            }
        }
        if(sim_.slideHeld){
            const Vec3 current=LocalVector(input.slideGrip,Sub(slideHand,input.slideGrip.position));
            const Vec3 movement=Sub(current,sim_.slideStart);
            // Relative to the weapon, not the world: moving both hands/body
            // together must not rack the slide. Large sideways escapes cancel.
            const float sideways=config_.slideRadius+(config_.chargingHandle?.035f:0.f);
            if(movement.x*movement.x+movement.y*movement.y>sideways*sideways&&!(config_.chargingHandle&&sim_.pulled)){
                sim_.slideHeld=false;sim_.pulled=false;
            }else {
                sim_.slideTravel=std::clamp(movement.z,0.f,config_.slidePullDistance);
                const float pullContact=config_.slidePullDistance-std::min(.005f,config_.slidePullDistance*.10f);
                const bool pullOnRelease=config_.chargingHandle&&release&&!sim_.chamber;
                if((input.gripDown||pullOnRelease)&&movement.z>=pullContact&&!sim_.pulled)PullSlide();
                sim_.returned=sim_.pulled&&std::fabs(movement.z)<=config_.slidePullDistance*.25f;
                // Pump/bolt requires a full back-and-forward cycle. Automatic
                // pistols still chamber on release after pulling the slide.
                if(release||(sim_.slideRequiresButton&&!input.mechanismMode)||
                   (!sim_.slideRequiresButton&&observed_.manualCycle&&sim_.returned)){
                    const bool cylinder=observed_.mechanism==Mechanism::Revolver&&!sim_.inserted;
                    if(sim_.pulled&&(observed_.mechanism==Mechanism::Revolver||!observed_.manualCycle||sim_.returned)){
                        if(cylinder)CloseAction();else Rack();
                    }else {sim_.slideHeld=false;sim_.pulled=false;}
                }
            }
        }
    }
    // Supply only AFTER an acknowledged ejection, in a separate transaction:
    // Ordinary supply draws only from reserve. Infinite test supply records any granted rounds
    // explicitly. No belt gesture or grip hold is needed in this test mode.
    if(config_.physicalMagazines&&(config_.testAutoMagazine||buttonControl)&&before.autoMagazinePending&&sim_.autoMagazinePending&&
       !sim_.held&&!sim_.inserted&&!sim_.slideHeld&&(buttonControl||input.debugMode||(poses&&armed_))){
        if(config_.testFloorMagazine&&config_.testInfiniteMagazines){
            testGrantedRounds_=std::max(0,snapshot.capacity-sim_.reserve);sim_.reserve+=testGrantedRounds_;}
        const int rounds=std::min(snapshot.capacity*(snapshot.pairedMagazine?2:1),sim_.reserve);
        if(config_.testFloorMagazine){
            floorSpawnRounds_=rounds;sim_.reserve-=rounds;
        }else if(!rounds&&!config_.refundEjectedMagazines){
            // The explicit test supply can still attach an empty magazine.
            sim_.held=true;sim_.autoMagazineAttached=true;
            sim_.heldPaired=observed_.pairedMagazine&&observed_.mechanism==Mechanism::Magazine;
        }else if(TakeMagazine())sim_.autoMagazineAttached=true;
        sim_.autoMagazinePending=false;sim_.snapSince=0;
    }
    CommandIfNeeded(before,snapshot);
    return Result(input,false);
}
} // namespace ReloadLogic
