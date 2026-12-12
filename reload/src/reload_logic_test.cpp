#include "reload_logic.hpp"
#include "reload_profiles.hpp"
#include "reload_grip.hpp"
#include "../../src/pocket_anchor.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

using namespace ReloadLogic;
namespace {
Snapshot Weapon(int count=8,bool chamber=true,int reserve=21){
    Snapshot s{};s.generation=1;s.weaponId=42;s.valid=s.supported=s.gameplay=true;
    s.nativeCount=count;s.chambered=chamber;s.capacity=7;s.reserve=reserve;return s;
}
struct Fixture {
    Engine engine;
    Snapshot s=Weapon();Input in{};Output out{};std::uint64_t counter=0;
    bool physical=false;
    explicit Fixture(const Config& config=Config{}):engine(config),physical(config.physicalMagazines){in.debugMode=true;}
    Output Tick(bool accept=true){
        in.frameId=++counter;in.timeMs=counter*10;
        out=engine.Tick(s,in);if(!physical)Check(out);
        if(out.command.valid){
            const auto c=out.command;
            assert(c.generation==s.generation&&c.weaponId==s.weaponId);
            assert(c.expectedCount==s.nativeCount&&c.expectedReserve==s.reserve&&c.expectedChamber==s.chambered);
            assert(c.count+c.reserve+c.worldDelta==s.nativeCount+s.reserve+c.testGrantedRounds);
            if(accept){s.nativeCount=c.count;s.reserve=c.reserve;s.chambered=c.chamber;}
            assert(engine.Acknowledge(c.id,accept));assert(!engine.Acknowledge(c.id,accept));
        }
        return out;
    }
    Output Do(DebugAction action,bool accept=true){
        in.debugAction=action;in.debugCommandId=counter+100;
        auto result=Tick(accept);in.debugAction=DebugAction::None;return result;
    }
    static void Check(const Output& o){
        if(!o.valid)return;
        assert(o.magRounds>=0&&o.magRounds<=7);
        assert(o.chamberRounds==0||o.chamberRounds==1);
        assert(o.reserve>=0&&o.heldMagRounds>=0&&o.heldMagRounds<=7);
        assert(o.nativeCountWanted==(o.mechanism==Mechanism::Revolver?o.magRounds:o.chamberRounds+(o.magInserted?o.magRounds:0)));
        assert(o.nativeReserveWanted==o.reserve+o.heldMagRounds);
        assert(o.holdingMagazine==(o.heldMagRounds>0));
        assert(!o.fireAllowed||(o.mechanism==Mechanism::Revolver?o.magInserted&&o.magRounds>0:o.chamberRounds==1));
    }
};
void ReceiverButtonWithoutOffhand(){
    Fixture weapon;weapon.in.debugMode=false;
    assert(weapon.Tick().paused);
    weapon.in.magReleasePressed=true;
    assert(weapon.Tick().magInserted);
    weapon.in.receiverButton=true;
    const auto ejected=weapon.Tick();
    assert(ejected.command.valid&&!ejected.magInserted&&weapon.s.nativeCount==1&&weapon.s.reserve==28);
    assert(!weapon.Tick().command.valid);

    Config configuration{};configuration.physicalMagazines=true;
    Fixture partiallyLoaded(configuration);partiallyLoaded.s=Weapon(4,true,8);
    partiallyLoaded.in.debugMode=false;
    const auto loaded=partiallyLoaded.Tick();
    assert(loaded.valid&&loaded.magInserted&&loaded.magRounds==3&&loaded.paused);
    partiallyLoaded.in.magReleasePressed=partiallyLoaded.in.receiverButton=true;
    const auto partial=partiallyLoaded.Tick();
    assert(partial.command.valid&&partial.command.worldDelta==3&&!partial.magInserted&&partial.chamberRounds==1&&
           partiallyLoaded.s.nativeCount==1&&partiallyLoaded.s.reserve==8);
    assert(!partiallyLoaded.Tick().command.valid);
}
void Tactical(){
    Fixture f;auto o=f.Tick();assert(o.magRounds==7&&o.chamberRounds==1&&o.fireAllowed);
    o=f.Do(DebugAction::Eject);assert(!o.magInserted&&o.chamberRounds==1&&f.s.nativeCount==1&&f.s.reserve==28);
    o=f.Do(DebugAction::TakeMagazine);assert(o.heldMagRounds==7&&o.reserve==21&&f.s.reserve==28);
    for(int i=0;i<20;++i){o=f.Tick();assert(o.heldMagRounds==7&&o.reserve==21);}
    o=f.Do(DebugAction::InsertMagazine);assert(o.magRounds==7&&o.chamberRounds==1&&f.s.nativeCount==8&&f.s.reserve==21);
    o=f.Tick();assert(o.fireAllowed);const int total=f.s.nativeCount+f.s.reserve;
    o=f.Do(DebugAction::PullSlide);assert(!o.slidePulled&&o.chamberRounds==1);
    o=f.Do(DebugAction::ReleaseSlide);assert(f.s.nativeCount+f.s.reserve==total);
    --f.s.nativeCount;f.s.chambered=true;o=f.Tick();assert(o.magRounds==6&&o.chamberRounds==1&&!o.command.valid);
}
void EmptyAndShots(){
    Fixture f;f.s=Weapon(0,false,10);auto o=f.Tick();assert(!o.fireAllowed);
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
    o=f.Do(DebugAction::InsertMagazine);assert(f.s.nativeCount==7&&f.s.reserve==3&&!f.s.chambered);
    o=f.Tick();assert(!o.fireAllowed&&o.state==State::NeedsChamber);
    o=f.Do(DebugAction::PullSlide);assert(o.slidePulled&&!o.fireAllowed&&!o.command.valid);
    o=f.Do(DebugAction::ReleaseSlide);assert(f.s.nativeCount==7&&f.s.chambered&&o.magRounds==6&&o.chamberRounds==1);
    o=f.Tick();assert(o.fireAllowed);
    for(int round=6;round>=0;--round){
        --f.s.nativeCount;f.s.chambered=f.s.nativeCount>0;o=f.Tick();
        assert(o.nativeCountWanted==round&&!o.command.valid);
        assert(o.magRounds==(round>0?round-1:0));assert(o.chamberRounds==(round>0?1:0));
    }
    assert(!o.fireAllowed&&f.s.reserve==3);
}
void ChamberWithMagazineOut(){
    Fixture f;f.Do(DebugAction::Eject);auto o=f.Tick();assert(o.fireAllowed&&o.chamberRounds==1);
    f.s.nativeCount=0;f.s.chambered=false;o=f.Tick();assert(o.magRounds==0&&o.chamberRounds==0&&!o.fireAllowed&&f.s.reserve==28);
}
void PartialAndNoAmmo(){
    Fixture f;f.s=Weapon(3,true,0);f.Tick();f.Do(DebugAction::Eject);
    auto o=f.Do(DebugAction::TakeMagazine);assert(o.heldMagRounds==2&&o.reserve==0);
    f.Do(DebugAction::InsertMagazine);assert(f.s.nativeCount==3&&f.s.reserve==0);
    Fixture empty;empty.s=Weapon(0,false,0);empty.Tick();empty.Do(DebugAction::Eject);
    for(int i=0;i<10;++i){o=empty.Do(DebugAction::TakeMagazine);assert(!o.holdingMagazine&&!o.command.valid);}
    empty.Do(DebugAction::InsertMagazine);empty.Do(DebugAction::PullSlide);o=empty.Do(DebugAction::ReleaseSlide);
    assert(!o.fireAllowed&&empty.s.nativeCount==0&&empty.s.reserve==0);
}
void ReservationAndExternalChanges(){
    Fixture f;f.Tick();f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
    const int original=f.s.reserve;auto o=f.Do(DebugAction::Cancel);
    assert(!o.holdingMagazine&&o.reserve==original&&f.s.reserve==original&&!o.command.valid);
    f.Do(DebugAction::TakeMagazine);f.s.reserve+=3;o=f.Tick();assert(o.reserve==24&&o.heldMagRounds==7);
    f.s.reserve=4;o=f.Tick();assert(o.reserve==0&&o.heldMagRounds==4&&!o.command.valid);
    o=f.Do(DebugAction::Cancel);assert(o.reserve==4&&o.heldMagRounds==0&&f.s.reserve==4);
}
void TransactionAndRepeatedCommands(){
    Fixture f;auto o=f.Do(DebugAction::Eject,false);assert(o.command.valid&&f.s.nativeCount==8);
    const auto rejectedId=o.command.id;o=f.Tick();assert(o.magInserted&&o.magRounds==7);
    assert(!f.engine.Acknowledge(rejectedId,true));
    f.in.debugAction=DebugAction::Eject;f.in.debugCommandId=900;o=f.Tick();assert(!o.magInserted);
    for(int i=0;i<30;++i){o=f.Tick();assert(!o.command.valid&&f.s.nativeCount==1&&f.s.reserve==28);}
    f.in.debugAction=DebugAction::TakeMagazine;f.in.debugCommandId=901;o=f.Tick();assert(o.heldMagRounds==7);
    for(int i=0;i<30;++i){o=f.Tick();assert(o.heldMagRounds==7&&f.s.reserve==28);}
    // Pending commands cannot be advanced or duplicated before acknowledgement.
    Engine e;Input in{};in.debugMode=true;in.debugAction=DebugAction::Eject;in.debugCommandId=1;
    Snapshot s=Weapon();o=e.Tick(s,in);assert(o.command.valid);const auto id=o.command.id;
    in.debugAction=DebugAction::TakeMagazine;in.debugCommandId=2;o=e.Tick(s,in);assert(o.command.id==id&&o.paused);
    assert(e.Acknowledge(id,true));o=e.Tick(s,in);assert(o.paused&&!o.command.valid); // cached pre-commit snapshot
    s.nativeCount=1;s.reserve=28;o=e.Tick(s,in);assert(o.holdingMagazine&&!o.command.valid);
}
void IdentityAndNativeRefill(){
    Fixture f;f.Tick();f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
    const int nativeReserve=f.s.reserve;++f.s.generation;f.s.weaponId=43;f.s.nativeCount=2;
    auto o=f.Tick();assert(o.magInserted&&!o.holdingMagazine&&o.reserve==nativeReserve&&o.chamberRounds==1&&o.magRounds==1);
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);f.s.nativeCount=5;
    o=f.Tick();assert(o.magInserted&&!o.holdingMagazine&&o.magRounds==4&&o.reserve==f.s.reserve);
    f.s.valid=false;o=f.Tick();assert(!o.valid&&!o.command.valid);
    f.s.valid=true;o=f.Tick();assert(o.valid&&o.magRounds==4&&!o.holdingMagazine);
}
Fixture Physical(){
    Config c;c.magazineTipOffset={};Fixture f(c);f.in.debugMode=false;f.in.trackingValid=true;
    f.in.magWell.position={0,0,0};f.in.slideGrip.position={0.5f,0,0};return f;
}
void PhysicalInsertionAndSlide(){
    auto f=Physical();f.s=Weapon(0,false,10);auto o=f.Tick();assert(o.armed);
    f.in.magReleasePressed=true;o=f.Tick();assert(!o.magInserted);
    f.in.magReleasePressed=false;f.in.offhand.position=o.pouchCenter;f.in.gripDown=true;
    o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7);
    f.in.offhand.position={0,0,-0.055f};o=f.Tick();assert(o.state==State::InsertingMagazine);
    f.in.offhand.position.z=-0.005f;f.Tick();f.in.gripDown=false;o=f.Tick();
    assert(o.magInserted&&f.s.nativeCount==7&&!f.s.chambered);
    f.Tick();f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;o=f.Tick();assert(o.state==State::HoldingSlide);
    f.in.offhand.position.z=0.08f;o=f.Tick();assert(o.slidePulled);
    f.in.gripDown=false;o=f.Tick();assert(o.chamberRounds==1&&o.magRounds==6&&f.s.chambered);
    o=f.Tick();assert(o.fireAllowed);
}
void HeldGripEntersPouch(){
    auto f=Physical();auto o=f.Tick();assert(o.armed);
    f.in.magReleasePressed=true;f.Tick();f.in.magReleasePressed=false;
    const int nativeReserve=f.s.reserve;
    f.in.offhand.position={2,0,0};f.in.gripDown=true;o=f.Tick();assert(!o.holdingMagazine);
    f.in.offhand.position=o.pouchCenter;o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7);
    assert(f.s.reserve==nativeReserve); // Reserve is committed only on insertion.
}
void InventoryAmmoUsesTrackedReach(){
    BeltHeading heading;
    Input reach{};reach.prioritySupply=true;
    Config belt{};belt.beltAmmoSupply=true;
    heading.Observe(0,{0,1.64f,0},{-.30f,1.30f,0},reach,belt,100);
    reach={};reach.prioritySupply=true;
    heading.Observe(.8f,{.12f,1.64f,.12f},{-.30f,.92f,0},reach,belt,130);
    assert(heading.yaw==0&&InventorySupplyZone(reach,belt)==SupplyZone::Belt);
    reach={};reach.prioritySupply=true;
    heading.Observe(1.f,{.12f,1.64f,.12f},{-.30f,.92f,.27f},reach,belt,160);
    assert(InventorySupplyZone(reach,belt)==SupplyZone::None);
    Config c;c.beltAmmoSupply=c.physicalMagazines=c.supplyConfirmation=true;
    c.pockets.enabled=true;c.bodyPouches=false;
    for(float side:{-1.f,1.f}){
        Fixture f(c);f.in.debugMode=false;f.in.trackingValid=f.in.trackedOffhandValid=true;
        f.in.supplyRelativeValid=true;f.in.eyeAboveFloor=1.64f;
        f.in.head.position={3,1.64f,2};f.in.head.forward={1,0,0};f.in.head.up={0,.6f,.8f};
        f.in.offhand.position={3,1.31f,2};f.in.supplyRelative={.6f,-.45f,-.5f};
        f.in.trackedOffhand={3,1.1f,2};f.in.slideGrip.position={3,1.3f,2.5f};f.in.magWell.position={3,1.2f,2.5f};
        assert(f.Tick().armed);
        f.in.gripDown=true;
        for(int i=0;i<60;++i)assert(!f.Tick().holdingMagazine);
        f.in.supplyRelative={0,0,0};assert(!f.Tick().holdingMagazine);
        f.in.supplyRelative={side*.26f,-.06f,.19f};
        assert(InventorySupplyZone(f.in,c)==SupplyZone::None&&!f.Tick().holdingMagazine);
        constexpr float height=-.72f;
        f.in.supplyRelative={side*.07f,height,-.43f};
        assert(InventorySupplyZone(f.in,c)==SupplyZone::None);
        assert(!f.Tick().holdingMagazine);
        f.in.supplyRelative={side*.26f,height,.22f};
        assert(InventorySupplyZone(f.in,c)==SupplyZone::None);
        f.in.prioritySupply=true;
        assert(InventorySupplyZone(f.in,c)==SupplyZone::Belt);
        f.in.prioritySupply=false;
        f.in.supplyRelative={side*.26f,height,.19f};
        assert(InventorySupplyZone(f.in,c)==SupplyZone::Belt);
        f.in.supplyBlocked=true;
        assert(!f.Tick().holdingMagazine);
        f.in.supplyBlocked=false;
        for(int i=0;i<8;++i){
            // Aim rotation, stick yaw or even a temporarily displaced game
            // retarget cannot move a zone defined by this physical pair.
            f.in.head.forward=i%2?Vec3{0,0,-1}:Vec3{-1,0,0};f.in.head.up={0,1,0};
            f.in.trackedOffhand={20.f,float(i),-45.f};
            assert(!f.Tick().holdingMagazine);
        }
        const auto take=f.Tick();assert(take.holdingMagazine&&take.heldMagRounds==7&&take.command.worldDelta==7&&f.s.reserve==14);
        for(int i=0;i<50;++i)assert(f.Tick().heldMagRounds==7&&f.s.reserve==14);
    }
    Fixture crouched(c);crouched.in.supplyRelativeValid=true;crouched.in.eyeAboveFloor=.82f;
    crouched.in.supplyRelative={-.31f,-.47f,0};assert(InventorySupplyZone(crouched.in,c)==SupplyZone::Belt);
    crouched.in.supplyRelative={-.31f,-.66f,0};assert(InventorySupplyZone(crouched.in,c)==SupplyZone::None);
    crouched.in.supplyRelative={.02f,-.47f,-.31f};assert(InventorySupplyZone(crouched.in,c)==SupplyZone::None);
    crouched.in.beltSupplyRelativeValid=true;crouched.in.beltSupplyRelative={-.31f,-.47f,.02f};
    assert(InventorySupplyZone(crouched.in,c)==SupplyZone::Belt);
    crouched.in.supplyRelative={-.31f,-.47f,0};crouched.in.beltSupplyRelative={.02f,-.47f,-.31f};
    assert(InventorySupplyZone(crouched.in,c)==SupplyZone::Belt); // Reaching can rotate the torso away.
    Fixture close(c);close.in.debugMode=false;close.in.trackingValid=close.in.supplyRelativeValid=true;
    close.in.supplyRelative={.2f,-.09f,.09f};close.in.slideGrip.position=close.in.offhand.position;
    close.in.magWell.position={0,-.16f,0};
    assert(close.Tick().armed);close.in.gripDown=true;
    assert(close.Tick().state==State::HoldingSlide); // A fresh squeeze on the mechanism wins.
    Fixture immediate(c);immediate.in.debugMode=false;immediate.in.trackingValid=immediate.in.supplyRelativeValid=true;
    immediate.in.supplyRelative={.28f,-.72f,.12f};immediate.in.slideGrip.position={5,0,0};
    immediate.in.magWell.position={5,-.16f,0};
    assert(immediate.Tick().armed);immediate.in.gripDown=true;assert(immediate.Tick().holdingMagazine);
}
void TrackedPistolSlideAndFixedMagazine(){
    const auto profile=ReloadProfiles::ForType(14);
    assert(profile.mechanism==Mechanism::Internal&&ReloadProfiles::SlidePistol(14)&&!ReloadProfiles::PhysicalMagazine(14,true));
    for(bool fixed:{false,true}){
        Config c;c.beltAmmoSupply=c.trackedSlideGrip=c.physicalMagazines=true;c.rackLoadedInternal=fixed;
        Fixture f(c);f.in.debugMode=false;f.in.trackingValid=f.in.trackedOffhandValid=true;
        if(fixed){f.s.mechanism=profile.mechanism;f.s.nativeCount=5;}
        f.in.offhand.position={0,0,0};f.in.slideGrip.position={.4f,0,0};f.in.magWell.position={.4f,-.15f,0};
        f.in.triggerGripValid=true;f.in.triggerGrip={.4f,-.08f,0};
        f.in.trackedOffhand=f.in.triggerGrip;assert(f.Tick().armed);
        f.in.gripDown=true;assert(f.Tick().state==State::Ready);
        f.in.trackedOffhand=f.in.slideGrip.position;
        for(int i=0;i<8;++i)assert(f.Tick().state==State::Ready);
        f.in.gripDown=false;f.Tick();
        f.in.gripDown=true;assert(f.Tick().state==State::HoldingSlide);
        f.in.trackedOffhand.z+=.09f;
        const auto pull=f.Tick();assert(pull.slidePulled&&pull.command.ejectedRounds==1&&!f.s.chambered);
        f.in.trackingValid=false;f.in.allowSlidePoseGap=true;
        assert(f.Tick().paused&&f.out.slidePulled);
        f.in.trackingValid=true;f.in.gripDown=false;
        assert(f.Tick().chamberRounds==1&&f.s.chambered);
    }
}
void RifleSideHandleGrasp(){
    Config config;
    config.physicalMagazines=config.trackedSlideGrip=true;
    for(float face:{-1.f,1.f})for(float roll:{0.f,1.f}){
        Fixture f(config);
        f.in.debugMode=false;
        f.in.trackingValid=f.in.trackedOffhandValid=true;
        f.in.slideGrip={{0,1,0},{0,0,-1},{roll,1-roll,0}};
        const Vec3 outward{face*(1-roll),face*roll,0};
        f.in.slideOutward=outward;
        f.in.magWell.position={2,0,0};
        const auto set=[&](float side,float along){
            f.in.offhand.position=f.in.trackedOffhand={outward.x*side,1+outward.y*side,along};
        };
        set(-.06f,0);
        assert(!SlideContact(f.in,config)&&f.Tick().armed);
        f.in.gripDown=true;
        assert(f.Tick().state!=State::HoldingSlide);
        set(.028f,.16f);
        assert(!SlideContact(f.in,config)&&f.Tick().state!=State::HoldingSlide); // Foregrip ahead of the action.
        set(.028f,-.02f);
        assert(SlideContact(f.in,config)&&f.Tick().state==State::HoldingSlide);
        set(.028f,-.11f);
        assert(f.Tick().slidePulled);
        f.in.gripDown=false;
        assert(f.Tick().chamberRounds==1);
    }
}
void WideSniperGripAndBrowningSlide(){
    Config rifle;
    rifle.physicalMagazines=rifle.trackedSlideGrip=rifle.wideSideHandle=true;
    rifle.reloadSlidePriority=true;
    for(float side:{-1.f,1.f}){
        Fixture sniper(rifle);
        sniper.s.manualCycle=true;
        auto& input=sniper.in;
        input.debugMode=false;
        input.trackingValid=input.trackedOffhandValid=true;
        input.slideGrip={{0,1,0},{0,0,-1},{0,1,0}};
        input.slideOutward={side,0,0};
        input.magWell.position={2,0,0};
        input.trackedOffhand=input.offhand.position={side*.115f,1.045f,-.043f};
        assert(SlideContact(input,rifle));
        auto narrow=rifle;narrow.wideSideHandle=false;
        assert(!SlideContact(input,narrow));
        input.trackedOffhand=input.offhand.position={-side*.090f,1.02f,0};
        assert(!SlideContact(input,rifle));
        input.trackedOffhand=input.offhand.position={side*.040f,1.04f,.16f};
        assert(!SlideContact(input,rifle));
        input.trackedOffhand=input.offhand.position={side*.115f,1.045f,-.043f};
        assert(sniper.Tick().armed);
        input.gripDown=true;
        const auto loaded=sniper.Tick();
        assert(loaded.state==State::Ready&&!loaded.canCycle);
        input.gripDown=false;
        --sniper.s.nativeCount;sniper.s.chambered=false;
        assert(sniper.Tick().canCycle);
        input.gripDown=true;
        assert(sniper.Tick().state==State::HoldingSlide);
        input.trackedOffhand.z-=.10f;input.offhand.position=input.trackedOffhand;
        assert(sniper.Tick().slidePulled);
        input.trackedOffhand.z+=.10f;input.offhand.position=input.trackedOffhand;
        const auto closed=sniper.Tick();
        assert(closed.state==State::Ready&&!closed.canCycle&&sniper.s.chambered);
    }
    Config pistol;
    pistol.physicalMagazines=pistol.trackedSlideGrip=pistol.topSlide=true;
    for(float side:{-1.f,1.f}){
        Fixture browning(pistol);
        auto& input=browning.in;
        input.debugMode=false;
        input.trackingValid=input.trackedOffhandValid=true;
        input.slideGrip={{0,1,0},{0,0,-1},{0,1,0}};
        input.magWell.position={0,.8f,0};
        input.triggerGripValid=true;input.triggerGrip={0,.90f,.01f};
        input.trackedOffhand=input.offhand.position=input.triggerGrip;
        assert(!SlideContact(input,pistol)&&browning.Tick().armed);
        input.gripDown=true;
        assert(browning.Tick().state!=State::HoldingSlide);
        input.trackedOffhand={side*.14f,1.04f,-.05f};
        input.offhand.position={side*.082f,1.048f,-.025f};
        assert(SlideContact(input,pistol)&&browning.Tick().state==State::HoldingSlide);
        input.allowSlidePoseGap=true;
        input.trackingValid=false;
        const auto paused=browning.Tick();
        assert(paused.paused&&paused.state==State::HoldingSlide&&!paused.slidePulled);
        input.trackingValid=true;
        input.trackedOffhand.z-=.085f;
        assert(browning.Tick().slidePulled);
        input.gripDown=false;
        assert(browning.Tick().chamberRounds==1);
    }
}
void M4RearHandleGrasp(){
    Config config;
    config.physicalMagazines=config.trackedSlideGrip=config.rearChargingHandle=true;
    for(float side:{-1.f,1.f})for(bool rolled:{false,true}){
        Fixture f(config);
        f.in.debugMode=false;
        f.in.trackingValid=f.in.trackedOffhandValid=true;
        f.in.slideGrip={{0,1,0},{0,0,-1},rolled?Vec3{1,0,0}:Vec3{0,1,0}};
        f.in.magWell.position={1,0,0};
        f.in.triggerGripValid=true;
        f.in.triggerGrip=rolled?Vec3{-.12f,1,0}:Vec3{0,.88f,0};
        f.in.trackedOffhand=f.in.offhand.position=f.in.triggerGrip;
        assert(!SlideContact(f.in,config));
        f.in.trackedOffhand=f.in.offhand.position={0,1,.20f};
        assert(!SlideContact(f.in,config));
        f.in.trackedOffhand=rolled?Vec3{.02f,1+side*.045f,-.05f}:Vec3{side*.045f,1.02f,-.05f};
        assert(SlideContact(f.in,config));
        f.in.offhand.position=f.in.trackedOffhand;
        assert(f.Tick().armed);
        f.in.gripDown=true;
        assert(f.Tick().state==State::HoldingSlide);
        f.in.trackedOffhand.z-=.09f;
        const auto cycle=f.Tick();
        assert(cycle.slidePulled&&cycle.command.ejectedRounds==1);
        f.in.gripDown=false;
        assert(f.Tick().chamberRounds==1);
    }
}
void HoldGripSupply(){
    Config c;c.physicalMagazines=true;c.holdGripForMagazine=true;c.magazineTipOffset={};
    Fixture f(c);f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={1,0,0};f.in.slideGrip.position={2,0,0};
    f.Tick();f.in.magReleasePressed=true;auto o=f.Tick();assert(!o.magInserted);
    f.in.magReleasePressed=false;f.in.gripDown=true;o=f.Tick();assert(!o.holdingMagazine);
    for(int i=0;i<39;++i){o=f.Tick();assert(!o.holdingMagazine);}
    const int reserve=f.s.reserve;o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7&&f.s.reserve==reserve-7);
    f.in.gripDown=false;o=f.Tick();assert(!o.holdingMagazine&&f.s.reserve==reserve-7);
    // A tracking interruption, another interaction, or an already held grip
    // must not create ammunition without a fresh, uninterrupted gesture.
    Fixture blocked(c);blocked.in.debugMode=false;blocked.in.trackingValid=true;blocked.in.offhand.position={1,0,0};blocked.in.slideGrip.position={2,0,0};
    blocked.Tick();blocked.in.magReleasePressed=true;blocked.Tick();blocked.in.magReleasePressed=false;
    blocked.in.gripDown=true;blocked.Tick();blocked.in.supplyBlocked=true;for(int i=0;i<50;++i)blocked.Tick();
    blocked.in.supplyBlocked=false;for(int i=0;i<50;++i)assert(!blocked.Tick().holdingMagazine);
    blocked.in.gripDown=false;blocked.Tick();blocked.in.gripDown=true;blocked.Tick();blocked.in.trackingValid=false;blocked.Tick();
    blocked.in.trackingValid=true;for(int i=0;i<50;++i)assert(!blocked.Tick().holdingMagazine);
    blocked.in.gripDown=false;blocked.Tick();blocked.in.gripDown=true;for(int i=0;i<41;++i)o=blocked.Tick();assert(o.holdingMagazine);
}
void BadInsertionAndShortSlide(){
    auto f=Physical();f.s=Weapon(0,false,10);f.Tick();f.in.magReleasePressed=true;auto o=f.Tick();
    f.in.magReleasePressed=false;f.in.offhand.position=o.pouchCenter;f.in.gripDown=true;f.Tick();
    f.in.offhand.position={0,0,-0.04f};f.in.offhand.forward={1,0,0};o=f.Tick();assert(o.state==State::HoldingMagazine);
    f.in.gripDown=false;o=f.Tick();assert(!o.holdingMagazine&&o.reserve==10&&f.s.reserve==10);
    // Perfect alignment without insertion motion is also insufficient.
    f.in.offhand.forward={0,0,1};f.in.offhand.position=o.pouchCenter;f.in.gripDown=true;f.Tick();
    f.in.offhand.position={0,0,-0.02f};f.Tick();f.in.gripDown=false;o=f.Tick();assert(!o.magInserted&&!o.holdingMagazine);
    f.in.debugMode=true;f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);f.in.debugMode=false;f.in.gripDown=false;f.Tick();
    f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;f.Tick();
    f.in.offhand.position.z=0.02f;f.Tick();f.in.gripDown=false;o=f.Tick();
    assert(!o.slidePulled&&!o.fireAllowed&&o.chamberRounds==0&&!f.s.chambered);
}
void PauseTrackingAndFreshNeutral(){
    auto f=Physical();auto o=f.Tick();assert(o.armed&&o.fireAllowed);
    f.in.trackingValid=false;f.in.magReleasePressed=true;o=f.Tick();assert(o.paused&&o.magInserted&&!o.fireAllowed);
    f.in.trackingValid=true;f.in.gripDown=true;o=f.Tick();assert(!o.armed&&o.magInserted);
    f.in.gripDown=false;o=f.Tick();assert(!o.armed); // release button still held
    f.in.magReleasePressed=false;o=f.Tick();assert(o.armed&&o.magInserted);
    f.in.magReleasePressed=true;o=f.Tick();assert(!o.magInserted);
    f.s.gameplay=false;f.in.magReleasePressed=false;o=f.Tick();assert(o.paused&&!o.armed);
    f.in.debugMode=true;f.Do(DebugAction::TakeMagazine);assert(!f.out.holdingMagazine); // debug never bypasses gameplay
    f.s.gameplay=true;f.in.trackingValid=false;o=f.Do(DebugAction::TakeMagazine);assert(o.holdingMagazine);
    f.s.gameplay=false;o=f.Do(DebugAction::Cancel);assert(!o.holdingMagazine&&!o.command.valid);
    f.s.gameplay=true;f.in.debugMode=false;f.in.trackingValid=true;f.in.poseAgeMs=101;o=f.Tick();assert(o.paused);
    f.in.poseAgeMs=0;f.in.head.position.x=std::numeric_limits<float>::quiet_NaN();o=f.Tick();assert(o.paused&&!o.command.valid);
}
void DuplicateFrameAndRotatedPouch(){
    auto f=Physical();f.in.head.forward={1,0,0};auto o=f.Tick();
    assert(std::fabs(o.pouchCenter.x-0.08f)<1e-5f&&std::fabs(o.pouchCenter.y+0.32f)<1e-5f&&std::fabs(o.pouchCenter.z-0.23f)<1e-5f);
    f.in.magReleasePressed=true;auto duplicate=f.engine.Tick(f.s,f.in);
    assert(duplicate.magInserted&&!duplicate.command.valid); // same frame cannot create a new edge
    o=f.Tick();assert(!o.magInserted);
}
void ChargingHandleOnApproach(){
    Config c{};c.physicalMagazines=c.chargingHandle=c.trackedSlideGrip=c.holdMechanismMode=true;
    c.slideRadius=.115f;c.slidePullDistance=.055f;
    Fixture f(c);f.s=Weapon(4,false,10);
    auto& in=f.in;in.debugMode=false;in.trackingValid=true;in.gripEdgesValid=true;in.trackedOffhandValid=true;
    in.magWell.position.x=3;
    in.offhand.position=in.trackedOffhand={.16f,0,0};
    f.Tick();
    in.gripDown=in.gripPressed=true;assert(f.Tick().state!=State::HoldingSlide);
    in.gripPressed=false;in.trackingValid=false;in.allowSlidePoseGap=true;
    assert(f.Tick().chargingApproach);
    in.trackingValid=true;
    in.offhand.position=in.trackedOffhand={.02f,0,0};
    assert(f.Tick().state==State::HoldingSlide);
    in.allowSlidePoseGap=true;in.trackingValid=false;
    auto out=f.Tick();assert(out.paused&&out.state==State::HoldingSlide&&!out.slidePulled);
    in.trackingValid=true;in.trackedOffhand={.135f,0,.052f};
    out=f.Tick();assert(out.slidePulled&&out.state==State::HoldingSlide);
    in.trackingValid=false;in.gripDown=false;in.confirmedGripUp=true;
    out=f.Tick();assert(out.command.valid&&f.s.chambered&&f.s.nativeCount==4&&f.s.reserve==10);

    Fixture late(c);late.s=Weapon(4,false,10);
    late.in=in;late.in.allowSlidePoseGap=late.in.confirmedGripUp=false;late.in.trackingValid=true;
    late.in.offhand.position=late.in.trackedOffhand={.16f,0,0};late.Tick();
    late.in.gripPressed=late.in.gripDown=true;late.Tick();late.in.gripPressed=false;
    for(unsigned i=0;i<25;++i)late.Tick();
    late.in.offhand.position=late.in.trackedOffhand={};
    assert(late.Tick().state!=State::HoldingSlide);
    late.in.gripDown=false;late.Tick();
    late.in.gripDown=late.in.gripPressed=true;
    assert(late.Tick().state==State::HoldingSlide);
    late.in.gripDown=late.in.gripPressed=false;late.in.trackedOffhand.z=.055f;
    assert(late.Tick().command.valid&&late.s.chambered&&late.s.nativeCount==4);
}
void SlideRequiresRelativeMotion(){
    auto f=Physical();f.s=Weapon(0,false,10);f.Tick();f.in.debugMode=true;
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);
    f.in.debugMode=false;f.in.gripDown=false;f.Tick();
    f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;f.Tick();
    f.in.offhand.position.z+=0.10f;f.in.slideGrip.position.z+=0.10f;
    auto o=f.Tick();assert(!o.slidePulled); // Whole gun/hand translation is not slide motion.
    f.in.offhand.position.x+=0.15f;o=f.Tick();assert(o.state==State::NeedsChamber&&!o.slidePulled);
    f.in.gripDown=false;f.Tick();f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;f.Tick();
    // Keeping the offhand still while moving the gun forward DOES pull the slide.
    f.in.slideGrip.position.z-=0.08f;o=f.Tick();assert(o.slidePulled);
    f.in.gripDown=false;f.Tick();assert(f.s.chambered);
}
void DeterministicConservationStress(){
    Fixture f;f.Tick();std::uint32_t random=0x47;
    for(int i=0;i<6000;++i){
        random=random*1664525u+1013904223u;
        const unsigned event=(random>>16)%11;
        if(event<6){f.Do(static_cast<DebugAction>(event+1));}
        else if(event==6&&f.s.chambered&&f.s.nativeCount>0){
            --f.s.nativeCount;f.s.chambered=f.s.nativeCount>0;f.Tick();
        }else if(event==7){f.s.reserve+=(random>>8)%5;f.Tick();}
        else if(event==8&&f.s.reserve>0){f.s.reserve-=std::min(f.s.reserve,static_cast<int>((random>>8)%5));f.Tick();}
        else if(event==9){++f.s.generation;f.Tick();}
        else {f.Tick();}
        const auto o=f.Tick();
        assert(o.nativeCountWanted==f.s.nativeCount);
        assert(o.nativeReserveWanted==f.s.reserve);
        assert(o.magRounds+o.chamberRounds+o.reserve+o.heldMagRounds==f.s.nativeCount+f.s.reserve);
    }
}

void Revolver(){
    Fixture f;f.s.mechanism=Mechanism::Revolver;f.s.nativeCount=3;f.s.capacity=6;
    f.Tick();auto o=f.Do(DebugAction::Eject);
    assert(o.actionOpen&&!o.fireAllowed&&f.s.nativeCount==3&&f.s.reserve==21&&!f.s.chambered);
    o=f.Do(DebugAction::TakeMagazine);assert(o.heldMagRounds==1&&f.s.reserve==21);
    o=f.Do(DebugAction::InsertMagazine,false);assert(o.command.valid&&f.s.nativeCount==3);
    o=f.Tick();assert(o.holdingMagazine&&o.actionOpen&&!o.fireAllowed);
    f.Do(DebugAction::InsertMagazine);f.Tick();assert(f.s.nativeCount==4&&f.s.reserve==20&&!f.s.chambered);
    for(int i=0;i<2;++i){f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);f.Tick();}
    assert(f.s.nativeCount==6&&f.s.reserve==18);
    o=f.Do(DebugAction::TakeMagazine);assert(!o.holdingMagazine&&!o.canTakeAmmo);
    o=f.Do(DebugAction::Eject);assert(!o.actionOpen&&f.s.chambered&&f.s.nativeCount==6);
    for(int i=5;i>=0;--i){f.s.nativeCount=i;f.s.chambered=i>0;o=f.Tick();assert(o.magRounds==i&&!o.command.valid);}
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
    o=f.Do(DebugAction::CloseAction);assert(o.actionOpen&&o.holdingMagazine); // Can't close through a held round.
    f.Do(DebugAction::Cancel);o=f.Do(DebugAction::CloseAction);f.Tick();assert(!o.actionOpen&&!f.s.chambered);
    // Spent cases are never refunded; partial opening/closing conserves ammo.
    assert(f.s.nativeCount+f.s.reserve==18);
}
void LooseRoundsAndManualShots(){
    Fixture f;f.s.mechanism=Mechanism::Internal;f.s.manualCycle=true;
    f.s.nativeCount=0;f.s.chambered=false;f.s.capacity=7;
    f.Tick();auto o=f.Do(DebugAction::Eject);assert(o.magInserted&&!o.command.valid);
    f.Do(DebugAction::TakeMagazine);o=f.Do(DebugAction::InsertMagazine);
    f.Tick();assert(f.s.nativeCount==1&&f.s.reserve==20&&!f.s.chambered);
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);f.Tick();assert(f.s.chambered);
    // Top up a live chamber without emptying the tube or adding capacity+1.
    for(int i=1;i<7;++i){f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);f.Tick();}
    assert(f.s.nativeCount==7&&f.s.reserve==14&&f.s.chambered);
    o=f.Do(DebugAction::TakeMagazine);assert(!o.holdingMagazine&&!o.command.valid);
    --f.s.nativeCount;f.s.chambered=false;o=f.Tick();assert(!o.fireAllowed&&o.chamberRounds==0&&o.magRounds==6);
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);o=f.Tick();assert(o.fireAllowed&&f.s.nativeCount==6&&f.s.reserve==14);
    f.Do(DebugAction::TakeMagazine);f.s.reserve=0;o=f.Tick();assert(!o.holdingMagazine); // External reserve spending cancels reservation.
    Fixture bolt;bolt.s=Weapon(4,true,8);bolt.s.manualCycle=true;bolt.Tick();
    --bolt.s.nativeCount;bolt.s.chambered=false;o=bolt.Tick();assert(o.chamberRounds==0&&o.magRounds==3&&!o.fireAllowed);
    bolt.Do(DebugAction::PullSlide);bolt.Do(DebugAction::ReleaseSlide);o=bolt.Tick();assert(o.fireAllowed&&bolt.s.nativeCount==3);
}
void ShotgunSupplyReach(){
    for(bool tube:{false,true})for(float side:{-1.f,1.f}){
        Config c;c.physicalMagazines=c.beltAmmoSupply=true;c.tubeLoading=tube;
        Fixture f(c);f.s=Weapon(2,true,7);
        f.s.mechanism=Mechanism::Internal;f.s.shellLoading=true;
        f.s.capacity=tube?5:2;
        if(!tube)f.s.nativeCount=1;
        const auto closed=f.Tick();
        f.in.supplyRelativeValid=true;f.in.eyeAboveFloor=1.72f;
        f.in.supplyRelative={side*.26f,-.72f,.22f};
        assert(!PriorityBeltSupply(f.s,&closed,c,false));
        assert(InventorySupplyZone(f.in,c)==SupplyZone::None);

        const auto opened=f.Do(DebugAction::Eject);
        assert(opened.actionOpen&&PriorityBeltSupply(f.s,&opened,c,false));
        assert(PriorityBeltSupply(f.s,nullptr,c,false)==tube); // No inherited break-action state.
        auto full=f.s;full.nativeCount=full.capacity;
        assert(!PriorityBeltSupply(full,&opened,c,false));
        auto emptyReserve=f.s;emptyReserve.reserve=0;
        assert(!PriorityBeltSupply(emptyReserve,&opened,c,false));

        f.in.prioritySupply=true;
        assert(InventorySupplyZone(f.in,c)==SupplyZone::Belt);
        f.in.supplyRelative={side*.06f,-.72f,-.31f};
        assert(InventorySupplyZone(f.in,c)==SupplyZone::None); // Reaching down in front still selects the world.
        f.in.supplyRelative={side*.26f,-.72f,.22f};
        f.in.offhand.position=f.in.supplyRelative; // Free hand is at the hip, away from the loading port.
        f.in.debugMode=false;f.in.trackingValid=true;
        assert(!f.Tick().holdingMagazine);
        f.in.gripDown=true;
        const auto grabbed=f.Tick();
        assert(grabbed.holdingMagazine&&grabbed.heldMagRounds==(tube?2:1));
    }
}

void ToggleShotgunLoading(){
    // Both the ordinary pump and SP12 tube use the same explicitly opened
    // single-shell receiver; box-magazine SP12 and bolt rifles stay separate.
    assert(ReloadProfiles::ShellLoading(26)&&ReloadProfiles::ShellLoading(7));
    assert(!ReloadProfiles::ShellLoading(7,true)&&!ReloadProfiles::ShellLoading(23)&&!ReloadProfiles::ShellLoading(31));
    for(bool pump:{false,true}){
        Config c;c.physicalMagazines=true;c.holdMechanismMode=true;c.releaseToSeat=true;
        Fixture f(c);f.s=Weapon(0,false,9);f.s.mechanism=Mechanism::Internal;
        f.s.manualCycle=pump;f.s.shellLoading=true;f.s.capacity=5;
        f.Tick();auto o=f.Do(DebugAction::TakeMagazine);assert(!o.holdingMagazine&&!o.canTakeAmmo);
        o=f.Do(DebugAction::Eject);assert(o.shellLoading&&o.actionOpen&&o.canTakeAmmo&&!o.canCycle&&!o.fireAllowed);
        for(int i=1;i<=5;++i){
            o=f.Do(DebugAction::TakeMagazine);assert(o.holdingMagazine&&o.heldMagRounds==1);
            o=f.Do(DebugAction::CloseAction);assert(o.actionOpen); // Held round must be resolved first.
            o=f.Do(DebugAction::InsertMagazine);f.Tick();assert(f.s.nativeCount==i&&f.s.reserve==9-i&&!f.s.chambered);
            assert(o.actionOpen&&!o.fireAllowed);
        }
        assert(!f.Do(DebugAction::TakeMagazine).holdingMagazine);
        o=f.Do(DebugAction::Eject,false);assert(o.command.valid); // Failed close rolls its latch back.
        f.Tick();assert(f.out.actionOpen&&!f.s.chambered&&f.s.nativeCount==5);
        f.Do(DebugAction::Eject);o=f.Tick();assert(!o.actionOpen&&o.fireAllowed&&f.s.chambered&&!o.canCycle);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={3,0,0};
        f.Tick();f.in.gripDown=true; // Keep the support grip for the entire firing string.
        for(int remaining=4;remaining>=0;--remaining){
            --f.s.nativeCount;f.s.chambered=false;o=f.Tick();
            assert(f.s.nativeCount==remaining&&f.s.reserve==4&&f.s.chambered==(remaining>0));
            o=f.Tick();assert(o.fireAllowed==(remaining>0)&&o.state!=State::HoldingSlide&&!o.canCycle);
        }
        f.in.gripDown=false;f.Tick();f.in.magReleasePressed=true;o=f.Tick();assert(o.actionOpen);
        f.in.magReleasePressed=false;f.Tick();f.in.trackingValid=false;f.Tick();
        f.in.magReleasePressed=true;f.in.trackingValid=true;f.Tick();assert(f.out.actionOpen&&!f.out.fireAllowed);
        // Resuming with A held is inert until the gesture is neutral again.
        f.in.magReleasePressed=true;f.Tick();assert(f.out.actionOpen);
        f.in.magReleasePressed=false;f.Tick();f.in.magReleasePressed=true;o=f.Tick();assert(!o.actionOpen&&!o.fireAllowed);
        f.in.magReleasePressed=false;f.Tick();f.in.debugMode=true;
        f.Do(DebugAction::Eject);assert(f.Tick().actionOpen);++f.s.generation;
        o=f.Tick();assert(!o.actionOpen&&!o.holdingMagazine); // A different native weapon lifetime cannot inherit the latch.
    }
    // A tube accepts a cartridge from the belt without opening a separate
    // loading action. Reserve commits when taking it; loading waits for release.
    Config tube;tube.physicalMagazines=tube.tubeLoading=tube.beltAmmoSupply=true;
    tube.guidedMagazineInsertion=tube.releaseToSeat=tube.requireSeatedMagazine=true;
    Fixture tracked(tube);tracked.s=Weapon(2,true,8);tracked.s.mechanism=Mechanism::Internal;
    tracked.s.shellLoading=true;tracked.s.capacity=5;
    tracked.in.debugMode=false;tracked.in.trackingValid=true;
    tracked.in.supplyRelative={.32f,-.72f,.17f};tracked.in.supplyRelativeValid=true;
    tracked.in.offhand.position={1,0,0};
    assert(tracked.Tick().canTakeAmmo);
    tracked.in.gripDown=true;auto shell=tracked.Tick();
    assert(shell.holdingMagazine&&shell.heldMagRounds==2&&tracked.s.reserve==6&&!shell.actionOpen);
    tracked.in.supplyRelative={0,-.6f,0};tracked.in.offhand.position={0,0,-.06f};
    for(unsigned n=0;n<16;++n)shell=tracked.Tick();
    assert(shell.magazineLatched&&tracked.s.nativeCount==2);
    tracked.in.gripDown=false;shell=tracked.Tick();
    assert(!shell.holdingMagazine&&tracked.s.nativeCount==4&&tracked.s.reserve==6);
    tracked.in.debugMode=true;
    tracked.Do(DebugAction::TakeMagazine);assert(tracked.out.heldMagRounds==1);
    tracked.Do(DebugAction::InsertMagazine);assert(tracked.s.nativeCount==5&&tracked.s.reserve==5);
    // Opening with a live chamber neither ejects nor refunds it, and closing
    // an empty tube cannot manufacture a round or mark it fireable.
    Fixture loaded;loaded.s=Weapon(3,true,4);loaded.s.mechanism=Mechanism::Internal;loaded.s.shellLoading=true;
    loaded.Tick();loaded.Do(DebugAction::Eject);loaded.Tick();assert(loaded.s.nativeCount==3&&!loaded.s.chambered);
    loaded.Do(DebugAction::Eject);assert(loaded.s.nativeCount==3&&loaded.s.chambered&&loaded.s.reserve==4);
}
void ManualRevolver(){
    Fixture f;f.s.mechanism=Mechanism::Revolver;f.s.manualCycle=true;f.s.capacity=6;f.s.nativeCount=6;
    auto o=f.Tick();assert(o.fireAllowed&&o.chamberRounds==0&&o.magRounds==6);
    --f.s.nativeCount;f.s.chambered=false;o=f.Tick();assert(!o.fireAllowed&&o.canCycle&&o.magRounds==5);
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);o=f.Tick();
    assert(o.fireAllowed&&f.s.nativeCount==5&&o.chamberRounds==0);
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);
    o=f.Do(DebugAction::CloseAction);f.Tick();assert(!o.actionOpen&&!f.s.chambered&&f.s.nativeCount==6);
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);o=f.Tick();assert(o.fireAllowed&&f.s.nativeCount==6&&f.s.reserve==20);
}
void BreakActionAirRifle(){
    assert(ReloadProfiles::BreakAction(22)&&ReloadProfiles::ShellLoading(22));
    Config c;c.physicalMagazines=true;c.releaseToSeat=true;
    Fixture f(c);f.s=Weapon(0,false,3);f.s.mechanism=Mechanism::Internal;
    f.s.shellLoading=true;f.s.capacity=1;
    assert(!f.Tick().fireAllowed);
    f.Do(DebugAction::Eject);assert(f.Tick().actionOpen);
    f.Do(DebugAction::TakeMagazine);assert(f.Tick().heldMagRounds==1);
    f.Do(DebugAction::InsertMagazine);auto o=f.Tick();
    assert(o.actionOpen&&!o.fireAllowed&&f.s.nativeCount==1&&f.s.reserve==2);
    assert(!f.Do(DebugAction::TakeMagazine).holdingMagazine);
    f.Do(DebugAction::CloseAction);o=f.Tick();assert(!o.actionOpen&&o.fireAllowed&&f.s.chambered);
    f.s.nativeCount=0;f.s.chambered=false;assert(!f.Tick().fireAllowed);
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);
    f.Do(DebugAction::CloseAction);o=f.Tick();assert(o.fireAllowed&&f.s.nativeCount==1&&f.s.reserve==1);
}
void PhysicalLooseAndCylinder(){
    auto f=Physical();f.s.mechanism=Mechanism::Internal;f.s.manualCycle=true;f.s.nativeCount=0;f.s.chambered=false;
    auto o=f.Tick();f.in.offhand.position=o.pouchCenter;f.in.gripDown=true;f.Tick();
    assert(f.out.holdingMagazine&&f.out.heldMagRounds==1);
    f.in.offhand.position={0,0,-.055f};f.Tick();f.in.offhand.position.z=-.005f;f.Tick();
    f.in.gripDown=false;f.Tick();f.Tick();assert(f.s.nativeCount==1&&!f.s.chambered);
    f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;f.Tick();
    f.in.offhand.position.z=.08f;f.Tick();f.in.gripDown=false;f.Tick();assert(!f.s.chambered); // Backward only fails.
    f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;f.Tick();
    f.in.offhand.position.z=.08f;f.Tick();f.in.offhand.position.z=0;f.Tick();
    f.in.gripDown=false;f.Tick();f.Tick();assert(f.s.chambered);
    // A full completed pull cannot survive a tracking outage.
    --f.s.nativeCount;f.s.chambered=false;f.Tick();f.in.debugMode=true;
    f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);f.in.debugMode=false;f.Tick();
    f.in.offhand.position=f.in.slideGrip.position;f.in.gripDown=true;f.Tick();f.in.offhand.position.z=.08f;f.Tick();
    f.in.trackingValid=false;f.Tick();f.in.trackingValid=true;f.in.gripDown=false;f.Tick();assert(!f.s.chambered);
    auto cylinder=Physical();cylinder.s.mechanism=Mechanism::Revolver;cylinder.s.nativeCount=2;cylinder.Tick();
    cylinder.in.magReleasePressed=true;cylinder.Tick();cylinder.in.magReleasePressed=false;cylinder.Tick();
    cylinder.in.offhand.position=cylinder.in.slideGrip.position;cylinder.in.gripDown=true;cylinder.Tick();
    assert(cylinder.out.state==State::HoldingCylinder);
    cylinder.in.offhand.position.z=.08f;cylinder.Tick();cylinder.in.gripDown=false;cylinder.Tick();cylinder.Tick();
    assert(!cylinder.out.actionOpen&&cylinder.s.chambered&&cylinder.s.nativeCount==2);
}
void NewFamiliesStressAndProfiles(){
    for(auto kind:{Mechanism::Revolver,Mechanism::Internal}){
        Fixture f;f.s.mechanism=kind;f.s.nativeCount=4;f.s.capacity=7;f.s.manualCycle=kind==Mechanism::Internal;
        f.Tick();std::uint32_t random=47;
        for(int i=0;i<4000;++i){random=random*1664525u+1013904223u;
            const auto event=(random>>16)%9;
            const int total=f.s.nativeCount+f.s.reserve;
            if(event<7)f.Do(static_cast<DebugAction>(event+1),(random&7)!=0);
            else if(event==7&&f.out.fireAllowed&&f.s.nativeCount>0){--f.s.nativeCount;
                f.s.chambered=!f.s.manualCycle&&f.s.nativeCount>0;}
            else {f.s.gameplay=false;f.Tick();f.s.gameplay=true;}
            const auto o=f.Tick();assert(o.nativeCountWanted==f.s.nativeCount&&o.nativeReserveWanted==f.s.reserve);
            assert(o.magRounds+o.chamberRounds+o.reserve+o.heldMagRounds==f.s.nativeCount+f.s.reserve);
            assert(f.s.nativeCount+f.s.reserve<=total&&f.s.nativeCount<=7);
        }
    }
    for(int type:{5,6,24,25,27,32,33,34,35,36}){
        assert(ReloadProfiles::AutomaticMagazine(type)&&ReloadProfiles::DetachableMagazine(type));
        assert(!ReloadProfiles::PhysicalMagazine(type,false)&&ReloadProfiles::PhysicalMagazine(type,true));
        assert(!ReloadProfiles::SameMagazine(type,2));
        Config c;c.physicalMagazines=true;Fixture f(c);f.s=Weapon(20,true,60);f.s.capacity=30;
        f.s.mechanism=ReloadProfiles::ForType(type).mechanism;f.Tick();
        auto o=f.Do(DebugAction::Eject);assert(o.command.worldDelta==19&&f.s.nativeCount==1&&f.s.reserve==60);
        f.Tick();o=f.Do(DebugAction::TakeMagazine);assert(o.holdingMagazine&&o.heldMagRounds==30&&f.s.reserve==30);
        o=f.Do(DebugAction::InsertMagazine);f.Tick();assert(f.s.nativeCount==31&&f.s.reserve==30&&f.s.chambered);
        f.s.nativeCount=0;f.s.chambered=false;f.Tick();f.Do(DebugAction::Eject);f.Tick();
        f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);f.Tick();assert(f.s.nativeCount==30&&!f.s.chambered&&f.s.reserve==0);
        f.Do(DebugAction::PullSlide);assert(!f.s.chambered);f.Do(DebugAction::ReleaseSlide);assert(f.s.chambered&&f.s.nativeCount==30);
    }
    for(int type:{4,7,28,29,30,31})assert(ReloadProfiles::PhysicalMagazine(type,true));
    for(int type:{17,22,23,26})assert(!ReloadProfiles::PhysicalMagazine(type,true));
    {
        Config c;c.physicalMagazines=true;c.guidedMagazineInsertion=c.requireSeatedMagazine=true;c.magazineTipOffset={};
        for(bool inverted:{false,true}){
            Fixture f(c);f.s=Weapon(1,true);f.s.magazinePresent=false;f.in.debugMode=false;f.in.trackingValid=true;
            f.in.offhand.position={2,0,0};f.in.slideGrip.position={4,0,0};f.Tick();
            f.in.worldMagazine=1;f.in.worldRounds=5;f.in.gripDown=true;f.Tick();assert(f.out.holdingMagazine);
            f.in.worldMagazine=0;f.in.offhand.position={0,0,0};f.in.offhand.forward=inverted?Vec3{0,0,-1}:Vec3{1,0,0};f.Tick();
            f.in.gripDown=false;auto o=f.Tick();assert(!o.holdingMagazine);
            assert(o.magInserted!=inverted&&f.s.nativeCount==(inverted?1:6)&&f.s.reserve==21);
        }
        Fixture f(c);f.s=Weapon(4,true);f.in.debugMode=false;f.in.trackingValid=true;f.in.slideGrip.position={4,0,0};f.Tick();
        f.in.gripDown=true;f.Tick();assert(f.out.state==State::RemovingMagazine);
        f.in.magReleasePressed=true;auto o=f.Tick();assert(o.holdingMagazine&&!o.magInserted&&o.heldMagRounds==3&&o.command.worldDelta==3&&f.s.nativeCount==1);
        f.in.magReleasePressed=false;f.Tick();assert(f.out.holdingMagazine&&!f.out.magInserted); // Button cannot instantly reinsert its captured magazine.
        f.in.offhand.position.z=-.04f;f.Tick();f.in.offhand.position.z=0;f.in.gripDown=false;o=f.Tick();
        assert(o.magInserted&&!o.holdingMagazine&&f.s.nativeCount==4&&f.s.reserve==21); // Withdraw, return, release to latch.
    }
    for(int type:{17,18,19,186})assert(ReloadProfiles::ForType(type).mechanism==Mechanism::Revolver);
    assert(ReloadProfiles::ForType(7).mechanism==Mechanism::Internal);
    assert(ReloadProfiles::ForType(7,true).mechanism==Mechanism::Magazine&&ReloadProfiles::PhysicalMagazine(7,true));
    for(int type:{7,22,23,26})assert(ReloadProfiles::ForType(type).mechanism==Mechanism::Internal);
    for(int type:{4,28,29,31})assert(ReloadProfiles::OperationSupported(type,1));
    for(int type:{2,3,5,6,10,30})assert(!ReloadProfiles::OperationSupported(type,1));
    for(int type:{0,15,296,320})assert(!ReloadProfiles::ForType(type).supported);
}
void PersistentMagazines(){
    Config config;config.physicalMagazines=true;Fixture f(config);
    f.s=Weapon(4,true,14);f.Tick();
    auto o=f.Do(DebugAction::Eject,false);assert(o.command.worldDelta==3&&f.s.nativeCount==4&&f.s.reserve==14);
    o=f.Tick();assert(o.magInserted&&o.magRounds==3);
    o=f.Do(DebugAction::Eject);assert(o.command.worldDelta==3&&f.s.nativeCount==1&&f.s.reserve==14&&f.s.chambered);
    o=f.Tick();assert(o.fireAllowed); // The chambered shot survives magazine removal.
    f.s.nativeCount=0;f.s.chambered=false;f.Tick();
    o=f.Do(DebugAction::TakeMagazine);assert(o.command.worldDelta==7&&f.s.reserve==7&&o.heldMagRounds==7);
    f.s.reserve+=2;o=f.Tick();assert(o.heldMagRounds==7&&o.reserve==9); // Floor ammo does not steal held rounds.
    o=f.Do(DebugAction::Cancel);assert(o.command.valid&&o.command.worldDelta==0&&f.s.reserve==9&&!o.holdingMagazine);
    f.Do(DebugAction::TakeMagazine);o=f.Do(DebugAction::InsertMagazine);
    assert(o.command.worldDelta==-7&&f.s.nativeCount==7&&f.s.reserve==2&&!f.s.chambered);
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);o=f.Tick();assert(o.fireAllowed&&f.s.nativeCount==7);
    // Grip extraction measures motion relative to the gun, keeps chamber ammo,
    // and a release drops the magazine instead of refunding it.
    Fixture hand(config);hand.in.debugMode=false;hand.in.trackingValid=true;
    hand.in.head.position={0,1.7f,0};hand.in.magWell.position={0,0,0};hand.in.slideGrip.position={1,0,0};
    hand.in.offhand.position={0,0,0};hand.Tick();hand.in.gripDown=true;o=hand.Tick();assert(o.state==State::RemovingMagazine);
    hand.in.magWell.position.z=.1f;hand.in.offhand.position.z=.1f;o=hand.Tick();assert(o.magInserted);
    hand.in.offhand.position.z=.05f;o=hand.Tick();assert(!o.magInserted&&o.holdingMagazine&&o.heldMagRounds==7);
    assert(hand.s.nativeCount==1&&hand.s.reserve==21&&o.command.worldDelta==7);
    hand.in.gripDown=false;o=hand.Tick();assert(o.command.valid&&!o.holdingMagazine&&hand.s.reserve==21);
    // A spare remains physically held even with a loaded gun. Only releasing
    // at the chest transfers its rounds to reserve; repeated held grip is inert.
    Fixture pickup(config);pickup.in.debugMode=false;pickup.in.trackingValid=true;pickup.in.offhand.position={5,0,0};pickup.Tick();
    pickup.in.worldMagazine=3;pickup.in.worldRounds=3;pickup.in.gripDown=true;o=pickup.Tick();
    assert(o.command.worldDelta==0&&pickup.s.reserve==21&&o.holdingMagazine&&o.magInserted);
    o=pickup.Tick();assert(!o.command.valid&&pickup.s.reserve==21&&o.holdingMagazine);
    pickup.in.worldMagazine=0;pickup.in.offhand.position=config.pouchOffset;pickup.in.gripDown=false;o=pickup.Tick();
    assert(o.command.stowMagazine&&o.command.worldDelta==-3&&pickup.s.reserve==24&&!o.holdingMagazine&&o.magInserted);
    // A recovered wrist can arrive already squeezing after a raw neutral
    // sample. Only the adapter's confirmed new edge may arm that first frame.
    Fixture recovered(config);auto& grip=recovered.in;
    grip.debugMode=false;grip.gripEdgesValid=true;grip.offhand.position={5,0,0};
    grip.trackingValid=true;recovered.Tick();
    grip.trackingValid=false;assert(recovered.Tick().paused);
    grip.trackingValid=true;grip.worldMagazine=3;grip.worldRounds=3;grip.gripDown=true;
    assert(!recovered.Tick().holdingMagazine);
    grip.gripPressed=true;o=recovered.Tick();
    assert(o.holdingMagazine&&o.heldMagRounds==3&&o.magInserted&&!o.paused);
    hand.in.worldMagazine=2;hand.in.worldRounds=3;hand.in.gripDown=true;o=hand.Tick();
    assert(o.holdingMagazine&&o.heldMagRounds==3&&o.command.worldDelta==0&&hand.s.reserve==21);
    hand.in.debugMode=true;o=hand.Do(DebugAction::InsertMagazine);assert(o.command.worldDelta==-3&&hand.s.nativeCount==4&&hand.s.chambered);
    Fixture absent(config);absent.s=Weapon(1,true);absent.s.magazinePresent=false;o=absent.Tick();assert(!o.magInserted&&o.magRounds==0);
    // Squeeze before entering a floor magazine's bounds, as with the belt.
    Fixture entering(config);entering.in.debugMode=false;entering.in.trackingValid=true;entering.in.offhand.position={5,0,0};entering.Tick();
    entering.in.gripDown=true;entering.Tick();entering.in.worldMagazine=4;entering.in.worldRounds=2;o=entering.Tick();
    assert(o.command.worldDelta==0&&o.holdingMagazine&&entering.s.reserve==21);
    o=entering.Tick();assert(!o.command.valid&&o.holdingMagazine&&entering.s.reserve==21);
    // A marked feed tip held at contact inserts without having to penetrate
    // another 3.5 cm. A tracking pause resets the contact timer.
    Fixture snap(config);snap.s=Weapon(1,true);snap.s.magazinePresent=false;snap.in.debugMode=false;snap.in.trackingValid=true;
    snap.in.offhand.position={0,0,-.06f};snap.in.slideGrip.position={2,0,0};snap.Tick();
    snap.in.worldMagazine=5;snap.in.worldRounds=3;snap.in.gripDown=true;o=snap.Tick();assert(o.holdingMagazine);
    snap.counter+=8;o=snap.Tick();assert(o.holdingMagazine);
    snap.in.trackingValid=false;snap.Tick();snap.in.trackingValid=true;snap.in.gripDown=false;snap.Tick();
    snap.in.gripDown=true;o=snap.Tick();assert(o.holdingMagazine);
    snap.counter+=8;o=snap.Tick();assert(o.holdingMagazine);
    snap.counter+=15;o=snap.Tick();assert(!o.holdingMagazine&&o.magInserted&&o.command.worldDelta==-3);
}
void TestAutoSupply(){
    Config config;config.physicalMagazines=true;config.testAutoMagazine=true;
    Fixture f(config);f.s=Weapon(4,true,10);f.in.offhand.position={4,0,0};f.Tick();
    auto o=f.Do(DebugAction::Eject,false);assert(o.autoMagazinePending&&!o.holdingMagazine&&o.command.worldDelta==3);
    o=f.Tick();assert(o.magInserted&&!o.autoMagazinePending&&!o.holdingMagazine&&f.s.reserve==10);
    o=f.Do(DebugAction::Eject);assert(!o.holdingMagazine&&o.autoMagazinePending&&f.s.nativeCount==1&&f.s.chambered);
    o=f.Tick(false);assert(o.holdingMagazine&&o.autoMagazineAttached&&o.heldMagRounds==7&&o.command.worldDelta==7);
    assert(f.s.reserve==10); // A failed model/ammo commit leaves the supply request available for retry.
    o=f.Tick();assert(o.holdingMagazine&&o.autoMagazineAttached&&f.s.reserve==3);
    f.in.debugMode=false;f.in.trackingValid=true;f.Tick();
    f.in.gripDown=true;f.Tick();f.in.gripDown=false;o=f.Tick();
    assert(o.holdingMagazine&&o.autoMagazineAttached&&!o.command.valid); // No grip hold required.
    f.in.offhand.position={0,0,-.06f};o=f.Tick();assert(o.holdingMagazine);
    f.counter+=15;o=f.Tick();assert(o.magInserted&&!o.holdingMagazine&&!o.autoMagazineAttached&&o.command.worldDelta==-7);
    assert(f.s.nativeCount==8&&f.s.reserve==3&&f.s.chambered);
    // Manual extraction drops the OLD magazine before issuing a different,
    // new magazine, without overlapping their two world-ammo transactions.
    f.in.offhand.position={0,0,0};f.in.gripDown=true;o=f.Tick();assert(o.state==State::RemovingMagazine);
    f.in.offhand.position.z=-.05f;o=f.Tick();assert(o.autoMagazinePending&&!o.holdingMagazine&&o.command.worldDelta==7);
    o=f.Tick();assert(o.holdingMagazine&&o.autoMagazineAttached&&o.heldMagRounds==3&&f.s.reserve==0);
    // An empty reserve still supplies an EMPTY visible magazine for fitting.
    Fixture empty(config);empty.s=Weapon(1,true,0);empty.Tick();empty.Do(DebugAction::Eject);
    o=empty.Tick();assert(o.holdingMagazine&&o.autoMagazineAttached&&o.heldMagRounds==0&&o.command.worldDelta==0);
    empty.Do(DebugAction::InsertMagazine);o=empty.Tick();assert(o.magInserted&&empty.s.nativeCount==1&&empty.s.reserve==0);
    // A pause cannot spawn anything or spend reserve; resume needs neutral.
    Fixture pause(config);pause.in.debugMode=false;pause.in.trackingValid=true;pause.in.offhand.position={4,0,0};pause.Tick();
    pause.in.magReleasePressed=true;pause.Tick();pause.in.trackingValid=false;o=pause.Tick();assert(o.paused&&!o.holdingMagazine);
    pause.in.trackingValid=true;pause.in.magReleasePressed=false;o=pause.Tick();assert(!o.holdingMagazine);
    o=pause.Tick();assert(o.holdingMagazine&&o.autoMagazineAttached);
}
void FloorSupplyAndLiveSlide(){
    Config config;config.physicalMagazines=true;config.testAutoMagazine=true;config.testFloorMagazine=true;config.testButtonInsert=true;
    Fixture f(config);f.s=Weapon(4,true,10);f.Tick();f.Do(DebugAction::Eject);
    auto o=f.Tick(false);assert(o.command.floorMagazine&&o.command.floorRounds==7&&!o.holdingMagazine&&f.s.reserve==10);
    o=f.Tick();assert(o.command.floorMagazine&&o.command.worldDelta==7&&f.s.reserve==3&&!o.holdingMagazine&&!o.canTakeAmmo);
    o=f.Tick();assert(!o.command.valid); // Exactly one replacement, not one per frame.
    f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={3,0,0};f.in.testButtonsValid=true;f.Tick();
    f.in.testInsertPressed=true;o=f.Tick();assert(!o.holdingMagazine&&!o.magInserted&&!o.command.valid);
    f.in.testInsertPressed=false;f.in.worldMagazine=2;f.in.worldRounds=7;f.in.gripDown=true;o=f.Tick();
    assert(o.holdingMagazine&&!o.autoMagazineAttached&&o.command.worldMagazine==2);
    f.in.gripDown=false;o=f.Tick();assert(!o.holdingMagazine&&!o.command.floorMagazine); // Release drops it; no automatic hand generation.
    Fixture slide(config);slide.Tick();assert(slide.out.canCycle&&slide.out.fireAllowed);
    o=slide.Do(DebugAction::PullSlide,false);assert(o.command.ejectedRounds==1&&o.command.worldDelta==1);
    o=slide.Tick();assert(slide.s.chambered&&o.chamberRounds==1); // Rejected opening cannot remove a round.
    o=slide.Do(DebugAction::PullSlide);assert(!slide.s.chambered&&slide.s.nativeCount==7&&o.slidePulled&&!o.fireAllowed);
    o=slide.Tick();assert(!o.command.valid); // Holding fully back ejects only once.
    o=slide.Do(DebugAction::ReleaseSlide);assert(slide.s.chambered&&slide.s.nativeCount==7&&o.magRounds==6);
    slide.Do(DebugAction::Eject); // Chamber survives removal; replacement is not yet issued.
    o=slide.Do(DebugAction::PullSlide);assert(!o.magInserted&&o.command.ejectedRounds==1&&slide.s.nativeCount==0);
    slide.Do(DebugAction::ReleaseSlide);o=slide.Tick();assert(!slide.s.chambered&&o.canCycle); // Racking an empty gun is allowed.
    // Relative motion: loaded slide, partial pull, full pull and a tracking gap.
    Config physical;physical.physicalMagazines=true;Fixture hand(physical);
    hand.in.debugMode=false;hand.in.trackingValid=true;hand.in.magWell.position={1,0,0};hand.Tick();
    hand.in.gripDown=true;o=hand.Tick();assert(o.state==State::HoldingSlide&&!o.fireAllowed);
    hand.in.offhand.position.z=.02f;o=hand.Tick();assert(o.chamberRounds==1&&!o.command.valid&&o.slideTravel>.01f);
    hand.in.slideGrip.position.z=.1f;hand.in.offhand.position.z=.12f;o=hand.Tick();assert(o.chamberRounds==1); // Whole gun motion.
    hand.in.offhand.position.z=.19f;o=hand.Tick();assert(o.command.ejectedRounds==1&&!hand.s.chambered);
    hand.in.trackingValid=false;hand.Tick();hand.in.trackingValid=true;hand.in.gripDown=false;o=hand.Tick();
    assert(!hand.s.chambered&&!o.command.valid); // Resume cannot feed a round from a cancelled pull.
}
}
int main(){
    InventoryAmmoUsesTrackedReach();TrackedPistolSlideAndFixedMagazine();
    {
        // Button storage outside every pouch preserves loaded ammunition and
        // returns precisely the loose magazine's remaining rounds, once.
        Config c;c.physicalMagazines=c.pockets.enabled=c.pockets.sharedPouch=true;
        c.pockets.right=0;c.pockets.up=-.46f;c.pockets.forward=.38f;c.pockets.radius=.18f;
        for(int rounds:{0,3,7}){
            Fixture f(c);f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={5,0,0};f.Tick();
            f.in.worldMagazine=1;f.in.worldRounds=rounds;f.in.gripDown=true;auto o=f.Tick();assert(o.holdingMagazine);
            f.in.worldMagazine=0;f.in.ammoStorePressed=f.in.magReleasePressed=true;o=f.Tick();
            assert(o.command.stowMagazine&&o.command.worldDelta==-rounds&&!o.holdingMagazine&&o.magInserted);
            assert(f.s.nativeCount==8&&f.s.chambered&&f.s.reserve==21+rounds);
            f.in.magReleasePressed=false;o=f.Tick();assert(!o.command.valid&&f.s.reserve==21+rounds);
        }
        Fixture rejected(c);rejected.in.debugMode=false;rejected.in.trackingValid=true;rejected.in.offhand.position={5,0,0};rejected.Tick();
        rejected.in.worldMagazine=1;rejected.in.worldRounds=3;rejected.in.gripDown=true;rejected.Tick();
        rejected.in.worldMagazine=0;rejected.in.ammoStorePressed=true;auto o=rejected.Tick(false);
        assert(o.command.stowMagazine&&rejected.s.reserve==21);
        rejected.in.ammoStorePressed=false;o=rejected.Tick();assert(o.holdingMagazine&&o.heldMagRounds==3);
        Fixture drop(c);drop.in.debugMode=false;drop.in.trackingValid=true;drop.in.offhand.position={5,0,0};drop.Tick();
        drop.in.worldMagazine=1;drop.in.worldRounds=3;drop.in.gripDown=true;drop.Tick();drop.in.worldMagazine=0;
        drop.in.offhand.position=PocketZones::Center(drop.in.head,c.pockets,0);drop.in.supplyConfirm=true;drop.in.gripDown=false;o=drop.Tick();
        assert(!o.holdingMagazine&&!o.command.stowMagazine&&drop.s.reserve==21); // Grip release always drops in shared mode.
        Config sides=c;sides.pockets.sharedPouch=false;sides.pockets.sidePouches=sides.pockets.confirmation=true;sides.pockets.right=.28f;
        Fixture sideDrop(sides);sideDrop.in.debugMode=false;sideDrop.in.trackingValid=true;sideDrop.in.offhand.position={5,0,0};sideDrop.Tick();
        sideDrop.in.worldMagazine=1;sideDrop.in.worldRounds=3;sideDrop.in.gripDown=true;sideDrop.Tick();sideDrop.in.worldMagazine=0;
        sideDrop.in.offhand.position=PocketZones::Center(sideDrop.in.head,sides.pockets,1);sideDrop.in.supplyConfirm=true;sideDrop.in.gripDown=false;o=sideDrop.Tick();
        assert(!o.holdingMagazine&&!o.command.stowMagazine&&sideDrop.s.reserve==21);
        Fixture paused(c);paused.in.debugMode=false;paused.in.trackingValid=true;paused.in.offhand.position={5,0,0};paused.Tick();
        paused.in.worldMagazine=1;paused.in.worldRounds=3;paused.in.gripDown=true;paused.Tick();
        paused.in.ammoStorePressed=true;paused.in.trackingValid=false;o=paused.Tick();assert(o.paused&&o.holdingMagazine&&!o.command.valid);
    }
    {
        // Wide physical receiver latches while held. Ammo changes only after
        // releasing grip; moving the gun keeps the clip attached to its well.
        Config c;c.physicalMagazines=c.requireSeatedMagazine=c.guidedMagazineInsertion=c.releaseToSeat=true;
        c.gripInstalledMagazine=false;c.reloadSlidePriority=true;c.confirmMagazineStow=true;
        c.magazineTipOffset={};c.wellEnterRadius=.15f;c.wellExitRadius=.20f;c.insertionSnapRadius=.08f;
        Fixture f(c);f.Tick();f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={.3f,0,0};f.in.slideGrip.position={2,0,0};f.Tick();
        f.in.gripDown=true;f.in.offhand.position={.12f,0,-.06f};
        for(unsigned i=0;i<20;++i)f.Tick();assert(f.out.magazineLatched&&f.out.holdingMagazine&&!f.out.magInserted&&f.s.nativeCount==1);
        f.in.offhand.position={1,0,0};f.in.magWell.position={.1f,.2f,.3f};f.Tick();
        assert(f.out.magazineLatched&&f.out.magazineTip.position.x==.1f&&!f.out.command.valid);
        f.in.trackingValid=false;f.in.allowMagazinePoseGap=true;
        for(unsigned i=0;i<4;++i){const auto gap=f.Tick();assert(gap.paused&&gap.magazineLatched&&!gap.command.valid);}
        f.in.trackingValid=true;assert(f.Tick().magazineLatched);
        f.in.gripDown=false;auto o=f.Tick();assert(!o.holdingMagazine&&!o.magazineLatched&&o.magInserted&&f.s.nativeCount==8);
        Fixture guided(c);guided.Tick();guided.Do(DebugAction::Eject);guided.Do(DebugAction::TakeMagazine);
        guided.in.debugMode=false;guided.in.trackingValid=true;guided.in.slideGrip.position={2,0,0};guided.Tick();
        guided.in.gripDown=guided.in.dockControllerValid=true;
        guided.in.offhand.position={.40f,0,-.05f};guided.in.dockControllerOffset={-.38f,0,0};
        for(unsigned i=0;i<20;++i)guided.Tick();assert(!guided.out.magazineLatched);
        guided.in.offhand.position.x=.30f;guided.in.dockControllerOffset.x=-.28f;
        guided.in.offhand.forward={0,0,-1};guided.in.dockControllerForward={0,0,-1};
        for(unsigned i=0;i<20;++i)guided.Tick();assert(!guided.out.magazineLatched);
        guided.in.dockControllerForward={0,0,1};
        for(unsigned i=0;i<20;++i)guided.Tick();assert(guided.out.magazineLatched&&guided.s.nativeCount==1);
        guided.in.trackingValid=false;guided.in.allowMagazinePoseGap=true;
        for(unsigned i=0;i<15;++i)guided.Tick();
        assert(guided.out.paused&&!guided.out.magazineLatched&&guided.s.nativeCount==1);
        guided.in.trackingValid=true;guided.in.gripDown=false;guided.in.offhand.position={1,0,0};
        assert(!guided.Tick().magInserted&&guided.s.nativeCount==1);
        guided.in.trackingValid=false;guided.in.allowMagazinePoseGap=false;guided.Tick();
        guided.in.trackingValid=true;guided.in.gripDown=true;guided.in.gripEdgesValid=true;
        const auto resumed=guided.Tick();assert(resumed.armed&&resumed.holdingMagazine&&!resumed.magazineLatched&&!resumed.command.valid);
        guided.in.offhand.position={.04f,0,-.05f};
        guided.in.offhand.forward={0,0,1};guided.in.dockControllerValid=false;
        for(unsigned i=0;i<20;++i)guided.Tick();assert(guided.out.magazineLatched);
        guided.in.gripDown=false;assert(guided.Tick().magInserted&&guided.s.nativeCount==8);
        Fixture installed(c);installed.in.debugMode=false;installed.in.trackingValid=true;
        installed.in.slideGrip.position={2,0,0};installed.Tick();installed.in.gripDown=true;
        for(unsigned i=0;i<15;++i)installed.Tick();assert(installed.out.magInserted&&!installed.out.holdingMagazine&&installed.out.state!=State::RemovingMagazine);
        Fixture full(c);full.in.debugMode=false;full.in.trackingValid=true;full.Tick();full.in.gripDown=true;full.Tick();
        assert(full.out.state!=State::HoldingSlide); // Loaded SMG overlap belongs to foregrip.
        full.in.debugMode=true;full.Do(DebugAction::Eject);full.in.debugMode=false;full.in.offhand.position={0,0,0};full.in.slideGrip.position={0,0,0};
        full.in.gripDown=false;full.Tick();full.in.gripDown=true;full.Tick();
        assert(full.out.chamberRounds==1&&!full.out.canCycle&&full.out.state!=State::HoldingSlide); // Removing a magazine does not empty the chamber.
        Fixture empty(c);empty.s=Weapon(0,false);empty.in.debugMode=false;empty.in.trackingValid=true;empty.Tick();
        empty.in.gripDown=true;empty.Tick();assert(empty.out.state==State::HoldingSlide);
        Fixture drop(c);drop.Tick();drop.Do(DebugAction::Eject);drop.Do(DebugAction::TakeMagazine);
        drop.in.debugMode=false;drop.in.trackingValid=true;drop.in.offhand.position=c.pouchOffset;drop.in.slideGrip.position={2,0,0};
        drop.Tick();drop.in.gripDown=true;drop.Tick();drop.in.gripDown=false;o=drop.Tick();
        assert(!o.holdingMagazine&&!o.command.stowMagazine&&drop.s.reserve==14); // Release at pouch drops, no ammo refund.
    }
    {
        Config c;c.physicalMagazines=true;c.testAutoMagazine=true;c.testFloorMagazine=true;c.testInfiniteMagazines=true;
        Fixture f(c);f.s=Weapon(1,true,0);f.Tick();f.Do(DebugAction::Eject);
        auto o=f.Tick(false);assert(o.command.floorMagazine&&o.command.floorRounds==7&&o.command.testGrantedRounds==7&&f.s.reserve==0);
        o=f.Tick();assert(o.command.floorRounds==7&&o.command.testGrantedRounds==7&&o.command.worldDelta==7&&f.s.reserve==0);
        o=f.Tick();assert(!o.command.valid); // One grant, not one per frame.
        f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={3,0,0};f.in.slideGrip.position={4,0,0};f.Tick();
        f.in.worldMagazine=1;f.in.worldRounds=7;f.in.gripDown=true;o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7);
        f.in.debugMode=true;o=f.Do(DebugAction::InsertMagazine);assert(o.magCapacity==7&&o.magRounds==7&&o.chamberRounds==1&&f.s.nativeCount==8);
    }
    {
        // A guided native receiver accepts lateral controller clearance,
        // while still requiring axial contact, alignment and steady hold.
        Config c;c.physicalMagazines=true;c.requireSeatedMagazine=true;c.guidedMagazineInsertion=true;c.magazineTipOffset={};c.insertionSnapRadius=.015f;
        Fixture f(c);f.Tick();f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.slideGrip.position={2,0,0};
        // A loose extended clip keeps its own feed tip even with a shorter
        // clip configured for the gun. Contact and rendering agree.
        f.in.magazineTipOverride=true;f.in.magazineTipOffset={0,0,.11f};
        f.in.offhand.position={.065f,0,-.15f};f.Tick();f.in.gripDown=true;auto o=f.Tick();
        for(unsigned i=0;i<20;++i)o=f.Tick();assert(!o.magInserted); // Too far below the contact plane.
        f.in.offhand.position.z=-.115f;for(unsigned i=0;i<20;++i)o=f.Tick();assert(o.magInserted&&!o.holdingMagazine);
        assert(std::fabs(o.magazineTip.position.z+.005f)<.00001f);
    }
    {
        Config c;c.physicalMagazines=true;c.requireSeatedMagazine=true;c.magazineTipOffset={};c.insertionSnapRadius=.015f;
        Fixture f(c);f.Tick();f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.magWell.position={0,0,0};f.in.slideGrip.position={2,0,0};
        f.in.offhand.position={0,0,-.08f};f.Tick();f.in.gripDown=true;f.Tick();
        f.in.offhand.position.z=-.03f;auto o=f.Tick();assert(!o.magInserted&&o.holdingMagazine);
        for(unsigned i=0;i<20;++i)o=f.Tick();assert(!o.magInserted); // 5 cm travel cannot seat a native clip 3 cm short.
        f.in.offhand.position.z=0;for(unsigned i=0;i<18;++i)o=f.Tick();assert(o.magInserted&&!o.holdingMagazine);
    }
    {
        // Comfort receiver: accept the outer corner of the contact cylinder,
        // not just its inscribed sphere. Use the same calibrated physical tip
        // as rendering, while retaining steady hold and no upside-down snap.
        Config c;c.physicalMagazines=c.requireSeatedMagazine=c.guidedMagazineInsertion=true;
        c.wellEnterRadius=.12f;c.wellExitRadius=.17f;c.insertionSnapRadius=.05f;c.insertionSnapMs=90;c.insertionAngleDegrees=75;
        c.magazineGripOffset={0,.035f,.025f};c.magazineGripPitchDegrees=-12;c.magazineGripRollDegrees=20;c.magazineTipOffset={0,0,.063f};
        Fixture f(c);f.Tick();f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.slideGrip.position={2,0,0};
        auto grip=ReloadGrip::Magazine(f.in.offhand,c);
        const auto offset=ReloadGrip::Add(grip.position,ReloadGrip::Scale(grip.forward,.063f));
        f.in.offhand.position={.115f-offset.x,-offset.y,-.045f-offset.z};
        f.Tick();f.in.gripDown=true;auto o=f.Tick();assert(o.state==State::InsertingMagazine&&!o.magInserted);
        assert(std::fabs(o.magazineTip.position.x-.115f)<.00001f&&std::fabs(o.magazineTip.position.z+.045f)<.00001f);
        for(unsigned i=0;i<12;++i)o=f.Tick();assert(o.magInserted&&!o.holdingMagazine);
        // Enlarged slide zone works from beside the gun; moving both hands
        // together still cannot eject a round. A 4 cm relative pull can.
        Config slide;slide.physicalMagazines=true;slide.slideRadius=.22f;slide.slidePullDistance=.035f;
        Fixture h(slide);h.in.debugMode=false;h.in.trackingValid=true;h.in.magWell.position={2,0,0};
        h.in.offhand.position={.18f,0,0};h.Tick();h.in.gripDown=true;o=h.Tick();assert(o.state==State::HoldingSlide);
        h.in.offhand.position.z+=.25f;h.in.slideGrip.position.z+=.25f;o=h.Tick();assert(!o.slidePulled&&o.chamberRounds==1);
        h.in.offhand.position.z+=.04f;o=h.Tick();assert(o.slidePulled&&o.chamberRounds==0&&o.command.ejectedRounds==1);
        h.in.gripDown=false;o=h.Tick();assert(o.chamberRounds==1&&o.magRounds==6);
    }
    {
        Config c;c.physicalMagazines=true;c.requireSeatedMagazine=true;Fixture f(c);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={4,0,0};f.Tick();
        f.in.worldMagazine=3;f.in.worldRounds=5;f.in.gripDown=true;auto o=f.Tick();assert(o.holdingMagazine&&o.magInserted);
        f.in.worldMagazine=0;f.in.magReleasePressed=true;o=f.Tick();assert(!o.magInserted&&o.holdingMagazine&&o.heldMagRounds==5&&o.command.worldDelta==7);
        f.in.magReleasePressed=false;f.in.debugMode=true;o=f.Do(DebugAction::InsertMagazine);assert(o.magInserted&&!o.holdingMagazine&&o.magRounds==5&&o.chamberRounds==1);
    }
    {
        Config c;c.physicalMagazines=true;Fixture f(c);f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={4,0,0};f.Tick();
        f.in.worldMagazine=4;f.in.worldRounds=12;f.in.gripDown=true;auto o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==12&&o.magInserted);
        f.in.worldMagazine=0;f.in.offhand.position=c.pouchOffset;f.in.gripDown=false;o=f.Tick();assert(o.command.stowMagazine&&f.s.reserve==33&&!o.holdingMagazine);
    }
    {
        for(const int type:{34,35,36}){
            Config config;config.physicalMagazines=true;
            config.chargingHandle=config.trackedSlideGrip=ReloadProfiles::ChargingHandle(type);
            assert(ReloadProfiles::OneHandChargingHandle(type)&&!ReloadProfiles::ForegripChargingHandle(type));
            config.slidePullDistance=ReloadProfiles::ForType(type).pull;
            Fixture compact(config);compact.in.debugMode=false;compact.in.trackingValid=true;
            compact.in.magWell.position={1,0,0};compact.in.trackedOffhandValid=true;
            for(int cycle=0;cycle<2;++cycle){
                compact.in.trackedOffhand={};compact.Tick();
                compact.in.gripDown=true;assert(compact.Tick().state==State::HoldingSlide);
                compact.in.trackedOffhand.z=config.slidePullDistance;
                const auto pulled=compact.Tick();assert(pulled.slidePulled&&pulled.command.ejectedRounds==1);
                compact.in.gripDown=false;assert(compact.Tick().chamberRounds==1);
                assert(compact.s.nativeCount==7-cycle);
            }
        }
    }
    {
        Config c;c.physicalMagazines=true;c.holdMechanismMode=true;c.slidePullDistance=.035f;
        Fixture f(c);f.in.debugMode=false;f.in.trackingValid=true;f.in.mechanismMode=false;
        f.in.magWell.position={3,0,0};f.Tick();f.in.gripDown=true;
        auto o=f.Tick();assert(o.state!=State::HoldingSlide); // Ordinary support grip.
        f.in.mechanismMode=true;o=f.Tick();assert(o.state!=State::HoldingSlide);
        f.in.gripDown=false;f.Tick();f.in.gripDown=true;o=f.Tick();assert(o.state==State::HoldingSlide);
        f.in.offhand.position.z=.04f;o=f.Tick();assert(o.slidePulled&&!o.chamberRounds);
        f.in.mechanismMode=false;o=f.Tick();assert(o.state!=State::HoldingSlide&&o.chamberRounds==1);
        for(unsigned i=0;i<6;++i){o=f.Tick();assert(o.state!=State::HoldingSlide);} // Grip stays held for foregrip.
        // Pump guns require both directions, then releasing A releases the
        // mechanism without forcing the physical support grip to be released.
        Fixture pump(c);pump.s.mechanism=Mechanism::Internal;pump.s.manualCycle=true;pump.s.chambered=false;pump.s.nativeCount=7;
        pump.in.debugMode=false;pump.in.trackingValid=true;pump.in.magWell.position={3,0,0};pump.in.mechanismMode=false;pump.Tick();
        pump.in.gripDown=true;pump.in.mechanismMode=true;assert(pump.Tick().state==State::HoldingSlide);
        pump.in.offhand.position.z=.04f;assert(pump.Tick().slidePulled);
        pump.in.offhand.position.z=0;pump.Tick();pump.in.mechanismMode=false;o=pump.Tick();assert(o.chamberRounds==1&&o.state!=State::HoldingSlide);
    }
    {
        // A snapped receiver preview remains cancelable through explicit
        // Store, with no inserted ammo and no stranded floating magazine.
        Config c;c.physicalMagazines=c.requireSeatedMagazine=c.guidedMagazineInsertion=c.releaseToSeat=true;
        Fixture f(c);f.s=Weapon(0,false,14);f.s.magazinePresent=false;
        f.Do(DebugAction::TakeMagazine);f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={3,0,0};f.Tick();
        f.in.gripDown=true;f.in.magazineTipOverride=true;f.in.magazineTipOffset={};f.in.offhand.position={};
        Output o{};for(unsigned i=0;i<20;++i)o=f.Tick();assert(o.magazineLatched&&o.holdingMagazine);
        f.in.ammoStorePressed=true;o=f.Tick();assert(o.command.stowMagazine&&!o.holdingMagazine&&!o.magInserted&&f.s.reserve==14);
    }
    {
        Config c;c.physicalMagazines=c.requireSeatedMagazine=c.guidedMagazineInsertion=c.releaseToSeat=true;
        Fixture f(c);f.s=Weapon(0,false,14);f.s.magazinePresent=false;
        f.Do(DebugAction::TakeMagazine);f.in.debugMode=false;f.in.trackingValid=true;f.in.offhand.position={3,0,0};f.Tick();
        f.in.gripDown=true;f.in.magazineTipOverride=true;f.in.magazineTipOffset={};f.in.offhand.position={};
        Output o{};for(unsigned i=0;i<20;++i)o=f.Tick();assert(o.magazineLatched);
        f.in.trackingValid=false;o=f.Tick();assert(o.holdingMagazine&&!o.magInserted);
        f.in.gripDown=false;f.in.confirmedGripUp=true;o=f.Tick();
        assert(o.command.valid&&!o.holdingMagazine&&!o.magazineLatched&&!o.magInserted&&f.s.nativeCount==0);
    }
    {
        // .121 made every long-gun bolt inaccessible unless A was held,
        // including the mandatory pump stroke after each Remington shot.
        Config c;c.physicalMagazines=true;c.holdMechanismMode=true;c.reloadSlidePriority=true;c.slidePullDistance=.035f;
        for(bool pump:{false,true}){
            Fixture f(c);f.s=Weapon(4,false,14);f.s.manualCycle=pump;
            f.s.mechanism=pump?Mechanism::Internal:Mechanism::Magazine;
            f.in.debugMode=false;f.in.trackingValid=true;f.in.mechanismMode=false;f.in.magWell.position={3,0,0};f.Tick();
            f.in.gripDown=true;auto o=f.Tick();assert(o.state==State::HoldingSlide);
            f.in.offhand.position.z=.04f;o=f.Tick();assert(o.slidePulled&&!o.chamberRounds);
            // A missing button cannot cancel this automatically granted grip.
            o=f.Tick();assert(o.state==State::HoldingSlide&&o.slidePulled);
            if(pump){f.in.offhand.position.z=0;o=f.Tick();assert(o.state!=State::HoldingSlide&&o.chamberRounds==1);}
            else {f.in.gripDown=false;o=f.Tick();assert(o.chamberRounds==1);}
            f.Tick();assert(f.s.nativeCount==4&&f.s.reserve==14);
            if(pump){
                // Native shot consumes exactly one round and clears readiness.
                --f.s.nativeCount;f.s.chambered=false;f.Tick();
                f.in.gripDown=false;f.Tick();f.in.gripDown=true;assert(f.Tick().state==State::HoldingSlide);
                f.in.offhand.position.z=.04f;f.Tick();f.in.gripDown=false;f.Tick();assert(!f.s.chambered); // Incomplete pump stays unfired.
                f.in.offhand.position.z=0;f.Tick();f.in.gripDown=true;f.Tick();f.in.offhand.position.z=.04f;f.Tick();
                f.in.offhand.position.z=0;f.Tick();o=f.Tick();assert(o.fireAllowed&&f.s.nativeCount==3&&f.s.reserve==14);
            }
        }
        assert(MechanismAvailable(true,false,false));assert(!MechanismAvailable(true,false,true));
        assert(MechanismAvailable(true,true,true)&&MechanismAvailable(true,false,true,true));
    }
    ReceiverButtonWithoutOffhand();Tactical();EmptyAndShots();ChamberWithMagazineOut();PartialAndNoAmmo();
    ReservationAndExternalChanges();TransactionAndRepeatedCommands();IdentityAndNativeRefill();
    PhysicalInsertionAndSlide();HeldGripEntersPouch();HoldGripSupply();BadInsertionAndShortSlide();PauseTrackingAndFreshNeutral();DuplicateFrameAndRotatedPouch();
    ChargingHandleOnApproach();SlideRequiresRelativeMotion();DeterministicConservationStress();
    Revolver();ManualRevolver();LooseRoundsAndManualShots();ShotgunSupplyReach();ToggleShotgunLoading();PhysicalLooseAndCylinder();NewFamiliesStressAndProfiles();
    PersistentMagazines();TestAutoSupply();FloorSupplyAndLiveSlide();
    {
        Config config;config.physicalMagazines=true;config.testAutoMagazine=true;config.testButtonInsert=true;
        Fixture button(config);button.s=Weapon(0,false,14);button.s.magazinePresent=false;
        button.in.debugMode=false;button.in.trackingValid=false;button.in.testButtonsValid=true;button.in.testInsertPressed=true;
        auto o=button.Tick();assert(!o.paused&&o.autoMagazinePending&&!o.magInserted);
        button.in.testInsertPressed=false;o=button.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7&&button.s.reserve==7);
        o=button.Tick();assert(o.magInserted&&!o.holdingMagazine&&button.s.nativeCount==7&&!button.s.chambered);
        // Button insertion never racks the slide or creates a chambered round.
        button.in.debugMode=true;button.Do(DebugAction::PullSlide);button.Do(DebugAction::ReleaseSlide);
        o=button.Tick();assert(o.fireAllowed&&button.s.chambered&&button.s.nativeCount==7);
        Config disabled=config;disabled.testButtonInsert=false;Fixture regular(disabled);
        regular.in.debugMode=false;regular.in.testButtonsValid=true;regular.in.testInsertPressed=true;
        o=regular.Tick();assert(o.paused&&!o.command.valid);
    }
    for(unsigned side=0;side<2;++side){
        Config c;c.physicalMagazines=true;c.pockets.enabled=true;c.testFloorMagazine=true;
        Fixture f(c);f.s=Weapon(4,true,14);f.in.debugMode=false;f.in.trackingValid=true;
        f.in.offhand.position={2,0,0};f.in.slideGrip.position={4,0,0};f.Tick();
        f.in.offhand.position=PocketZones::Center(f.in.head,c.pockets,side);f.in.gripDown=true;
        auto o=f.Tick();assert(o.holdingMagazine&&o.magInserted&&o.heldMagRounds==7&&o.reserve==7&&f.s.nativeCount==4);
        f.Tick();f.in.offhand.position={2,0,0};f.in.magReleasePressed=true;o=f.Tick();
        assert(!o.magInserted&&o.holdingMagazine&&o.heldMagRounds==7&&o.command.worldDelta==3&&f.s.nativeCount==1);
        f.in.magReleasePressed=false;f.in.debugMode=true;o=f.Do(DebugAction::InsertMagazine);
        assert(o.magInserted&&!o.holdingMagazine&&o.magRounds==7&&o.chamberRounds==1&&f.s.nativeCount==8);
        f.in.debugMode=false;f.in.gripDown=false;f.Tick();
        f.in.worldMagazine=1;f.in.worldRounds=3;f.in.gripDown=true;o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==3);
        f.in.worldMagazine=0;f.in.offhand.position=PocketZones::Center(f.in.head,c.pockets,1-side);f.in.gripDown=false;o=f.Tick();
        assert(o.command.stowMagazine&&o.reserve==10&&!o.holdingMagazine&&f.s.nativeCount==8);
        // Empty pockets never manufacture ammunition; holding Grip consumes
        // one reservation, with the inserted magazine unchanged.
        Fixture empty(c);empty.s=Weapon(4,true,0);empty.in.debugMode=false;empty.in.trackingValid=true;
        empty.in.offhand.position={2,0,0};empty.Tick();empty.in.gripDown=true;
        empty.in.offhand.position=PocketZones::Center(empty.in.head,c.pockets,side);o=empty.Tick();assert(!o.holdingMagazine&&!o.command.valid);
    }
    {
        Config c;c.pockets.enabled=true;Pose head{};head.position={-110,1.65f,4};head.forward={.6f,-.8f,0};
        const auto left=PocketZones::Center(head,c.pockets,0),right=PocketZones::Center(head,c.pockets,1);
        assert(std::fabs(left.y-(1.65f+c.pockets.up))<.00001f&&std::fabs(right.y-(1.65f+c.pockets.up))<.00001f);
        assert(PocketZones::Contact(head,left,c.pockets)==0&&PocketZones::Contact(head,right,c.pockets)==1);
        assert(PocketZones::Contact(head,head.position,c.pockets)<0);
    }
    for(unsigned side=0;side<2;++side){
        Config c;c.physicalMagazines=true;c.pockets.enabled=true;Fixture f(c);f.s=Weapon(4,true,14);
        f.in.debugMode=false;f.in.trackingValid=true;f.in.pocketFrameValid=true;f.in.pocketFrame.position={-110,1.7f,4};
        f.in.offhand.position={2,0,0};f.in.magazineHandValid=true;f.in.magazineHand.position={2,0,0};f.Tick();
        const auto centre=PocketZones::Center(f.in.pocketFrame,c.pockets,side);
        // Looking and leaning down move the HMD, while the belt reference
        // and actual rendered palm stay put. A clamped raw target can differ.
        f.in.head.position={-109.7f,1.25f,4.2f};f.in.head.forward={1,0,0};
        f.in.magazineHand.position=centre;f.in.gripDown=true;auto o=f.Tick();
        assert(o.holdingMagazine&&o.heldMagRounds==7&&o.magInserted&&o.reserve==7);
        f.Tick();f.in.gripDown=false;o=f.Tick();assert(o.command.stowMagazine&&o.reserve==14&&f.s.nativeCount==4);
    }
    {
        PocketZones::Anchor belt;float origin[3]{},correction[3]{};
        belt.Correction(47,1,1,origin,false,correction);
        origin[0]=.23f;belt.Correction(47,1,1,origin,true,correction);
        assert(std::fabs(.23f-correction[0])<.00001f); // Actor followed leaning HMD; belt remains at zero.
        assert(std::fabs(2.23f-correction[0]-2)<.00001f); // Stick locomotion still moves that belt by 2 m.
        belt.Correction(47,1,1,origin,false,correction);assert(correction[0]==0); // Upright physical walking can rebase.
        origin[0]=.4f;belt.Correction(47,1,2,origin,true,correction);assert(correction[0]==0); // Recenter cannot retain an old offset.
        PocketZones::BeltHeading yaw;Vec3 forward{0,0,1};yaw.Direction(47,1,1,false,false,forward);
        forward={1,0,0};yaw.Direction(47,1,1,true,false,forward);
        assert(std::fabs(forward.x)<.001f&&forward.z>.999f); // Inspecting the pouch cannot rotate it away.
        forward={0,0,-1};yaw.Direction(47,1,1,true,true,forward);
        assert(forward.x>.999f&&std::fabs(forward.z)<.001f); // Explicit stick turn still rotates the belt.
        forward={0,0,-1};yaw.Direction(47,1,2,true,false,forward);assert(forward.z<-.999f); // Recenter clears the lease.
    }
    {
        Config c;c.physicalMagazines=true;c.pockets.enabled=true;c.pockets.confirmation=true;
        c.supplyConfirmation=true;
        c.pockets.right=0;c.pockets.up=-.28f;c.pockets.forward=.14f;c.pockets.radius=.26f;
        assert(PocketZones::Valid(c.pockets));
        Fixture f(c);f.s=Weapon(4,true,14);f.in.debugMode=false;f.in.trackingValid=true;
        f.in.magWell.position={2,0,0};f.in.slideGrip.position={3,0,0};f.Tick();
        f.in.offhand.position=PocketZones::Center(f.in.head,c.pockets,0);f.in.gripDown=true;
        auto o=f.Tick();assert(o.canTakeAmmo&&!o.holdingMagazine);
        for(unsigned i=0;i<10;++i)assert(!f.Tick().holdingMagazine);
        f.in.supplyConfirm=f.in.magReleasePressed=true;o=f.Tick();
        assert(o.holdingMagazine&&o.magInserted&&o.heldMagRounds==7); // Confirm must not eject held weapon.
        f.in.supplyConfirm=false;f.in.magReleasePressed=false;f.Tick();f.in.gripDown=false;o=f.Tick();
        assert(!o.command.stowMagazine&&!o.holdingMagazine&&f.s.reserve==7); // Confirmed pockets never collect on GRIP release.
    }
    {
        Config c;c.physicalMagazines=true;c.pockets.enabled=c.pockets.confirmation=true;
        c.supplyConfirmation=true;
        c.pockets.right=0;c.pockets.up=-.32f;c.pockets.forward=.04f;c.pockets.radius=.11f;
        Fixture f(c);f.s=Weapon(4,true,14);f.in.debugMode=false;f.in.trackingValid=true;
        f.in.magWell.position={2,0,0};f.in.slideGrip.position={3,0,0};f.Tick();
        f.in.offhand.position=PocketZones::Center(f.in.head,c.pockets,0);f.in.offhand.position.x+=.18f;
        assert(PocketZones::Contact(f.in.head,f.in.offhand.position,c.pockets)<0);
        f.in.gripDown=true;auto o=f.Tick();assert(o.canTakeAmmo&&!o.holdingMagazine);
        f.in.supplyConfirm=true;o=f.Tick();assert(o.holdingMagazine&&o.magInserted);
    }
    {
        Config c;c.physicalMagazines=true;Fixture f(c);f.in.debugMode=false;f.in.trackingValid=true;
        f.in.offhand.position={0,0,0};f.in.magWell.position={.08f,0,0};f.in.slideGrip.position={2,0,0};f.Tick();
        f.in.worldMagazine=1;f.in.worldRounds=3;f.in.worldMagazineDistance=.01f;f.in.gripDown=true;
        const auto o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==3&&o.magInserted);
    }
    {
        // A spare enters the physical hand, with reserve conserved. Neither
        // stow confirmation nor the IK-clamped animation palm controls supply.
        Config c;c.physicalMagazines=c.requireSeatedMagazine=c.guidedMagazineInsertion=true;
        c.pockets.enabled=c.pockets.confirmation=true;c.pockets.right=0;
        c.pockets.up=-.32f;c.pockets.forward=.22f;c.pockets.radius=.22f;
        Fixture f(c);f.s=Weapon(1,true,14);f.in.debugMode=false;f.in.trackingValid=true;
        f.in.offhand.position={2,0,0};f.in.magWell.position={3,0,0};f.in.slideGrip.position={4,0,0};f.Tick();
        f.in.storageHandValid=true;f.in.storageHand=PocketZones::Center(f.in.head,c.pockets,0);
        f.in.magazineHandValid=true;f.in.magazineHand.position={2,0,0};f.in.gripDown=true;
        auto o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7&&o.magInserted&&f.s.reserve==7);
        for(unsigned i=0;i<30;++i){o=f.Tick();assert(o.holdingMagazine&&o.heldMagRounds==7&&f.s.nativeCount==1&&f.s.reserve==7);}
        f.in.gripDown=false;o=f.Tick();assert(!o.holdingMagazine&&!o.command.stowMagazine&&f.s.reserve==7);
    }
    RifleSideHandleGrasp();
    WideSniperGripAndBrowningSlide();
    M4RearHandleGrasp();
    BreakActionAirRifle();
    {
        Config c;c.bodyPouches=false;c.physicalMagazines=true;
        Fixture f(c);f.s=Weapon(1,true,14);f.in.debugMode=false;f.in.trackingValid=true;
        f.in.offhand.position=c.pouchOffset;f.in.magWell.position={3,0,0};f.in.slideGrip.position={4,0,0};
        f.Tick();f.in.gripDown=true;
        for(unsigned i=0;i<20;++i)assert(!f.Tick().holdingMagazine); // Disabled pockets cannot fall back to the old chest supply sphere.
    }
    std::puts("Reload logic PASS: magazines, partial cylinders, individual shells, manual back/forward cycles, 14000 stress events, conservation, rollback, geometry, tracking recovery and identity changes.");
}
