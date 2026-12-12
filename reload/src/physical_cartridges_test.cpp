#include "physical_cartridges.hpp"
#include "reload_profiles.hpp"
#include <cassert>
#include <cstdio>
#include <cmath>
using namespace ReloadLogic;
namespace {
struct Fixture {
    Config config{}; Engine engine; PhysicalCartridges::World world;
    Snapshot snapshot{}; Input input{}; Output output{}; unsigned type; std::uint64_t frame=0;
    explicit Fixture(unsigned weapon,Mechanism mechanism):engine(Physical()),type(weapon){
        snapshot.generation=1;snapshot.weaponId=42;snapshot.valid=snapshot.supported=snapshot.gameplay=true;
        snapshot.mechanism=mechanism;snapshot.capacity=5;snapshot.reserve=8;
        snapshot.manualCycle=mechanism==Mechanism::Internal;snapshot.magazinePresent=true;
        input.debugMode=true;input.head.position={0,1.6f,0};input.offhand.position={.3f,1.1f,0};
        input.magWell.position={0,1,1};input.slideGrip.position={0,1,1};
        world.Reset(10,20);Tick();
    }
    static Config Physical(){Config c;c.physicalMagazines=true;c.releaseToSeat=true;c.gripInstalledMagazine=false;c.guidedMagazineInsertion=true;c.pouchOffset={0,-.3f,0};return c;}
    int Total()const{int total=snapshot.nativeCount+snapshot.reserve;for(auto& e:world.entries)if(e.live)total+=e.rounds;return total;}
    Output Tick(bool accept=true){
        auto before=output;input.frameId=++frame;input.timeMs=frame*20;auto next=engine.Tick(snapshot,input);
        if(next.command.valid){const auto c=next.command;const bool ready=world.Prepare(type,before,next,input,
            snapshot.mechanism==Mechanism::Revolver?123:0);
            accept=accept&&ready;
            assert(c.count+c.reserve+c.worldDelta==snapshot.nativeCount+snapshot.reserve);
            world.Commit(c.id,accept);assert(engine.Acknowledge(c.id,accept));assert(!engine.Acknowledge(c.id,accept));
            if(accept){snapshot.nativeCount=c.count;snapshot.reserve=c.reserve;snapshot.chambered=c.chamber;}
            else next=before;
        }
        output=next;world.MoveHeld(output.magazineTip);return output;
    }
    Output Do(DebugAction action,bool accept=true){input.debugAction=action;input.debugCommandId=frame+100;auto o=Tick(accept);input.debugAction=DebugAction::None;return o;}
    void ArmHeld(){input.debugMode=false;input.trackingValid=true;input.gripDown=false;Tick();input.gripDown=true;Tick();}
};
void Mechanisms(){
    for(auto mechanism:{Mechanism::Internal,Mechanism::Revolver}){
        Fixture f(mechanism==Mechanism::Internal?7:17,mechanism);assert(f.Total()==8);
        if(mechanism==Mechanism::Revolver){f.Do(DebugAction::Eject);assert(f.output.actionOpen);}
        for(unsigned i=0;i<3;++i){
            const int rounds=mechanism==Mechanism::Revolver&&i<2?2:1;
            const int loaded=f.snapshot.nativeCount;
            f.Do(DebugAction::TakeMagazine);
            assert(f.output.holdingMagazine&&f.world.Held()>=0&&f.output.heldMagRounds==rounds&&f.snapshot.reserve==8-loaded-rounds&&f.Total()==8);
            f.Do(DebugAction::InsertMagazine);
            assert(!f.output.holdingMagazine&&f.world.Held()<0&&f.snapshot.nativeCount==loaded+rounds&&f.Total()==8);
        }
        if(mechanism==Mechanism::Revolver){f.Do(DebugAction::CloseAction);f.Tick();assert(f.output.fireAllowed);}
        else{assert(!f.output.fireAllowed);f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);f.Tick();assert(f.output.fireAllowed&&f.Total()==8);}
    }
}
void DropPickupStore(){
    Fixture f(26,Mechanism::Internal);f.Do(DebugAction::TakeMagazine);const int slot=f.world.Held();assert(slot>=0);
    f.ArmHeld();f.input.offhand.position={.7f,1.2f,.8f};f.input.gripDown=false;f.Tick();
    assert(!f.output.holdingMagazine&&f.world.Held()<0&&f.world.entries[slot].live&&f.Total()==8);
    const auto dropped=f.world.entries[slot].pose.position;assert(dropped.x>.6f&&dropped.z>.7f);
    assert(f.world.Nearest(26,dropped,{0,0,1})==slot&&f.world.Nearest(7,dropped,{0,0,1})==-1);
    f.input.worldMagazine=slot+1;f.input.worldRounds=1;f.input.worldMagazineDistance=.01f;f.input.gripDown=true;f.Tick();
    assert(f.output.holdingMagazine&&f.world.Held()==slot&&f.snapshot.reserve==7&&f.Total()==8);
    f.input.worldMagazine=0;f.input.ammoStorePressed=true;f.Tick();
    assert(!f.output.holdingMagazine&&f.world.Held()<0&&!f.world.entries[slot].live&&f.snapshot.reserve==8&&f.Total()==8);
}
void RevolverPairAndLastChamber(){
    Fixture f(17,Mechanism::Revolver);
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
    const auto slot=f.world.Held();assert(slot>=0&&f.world.entries[slot].rounds==2);
    f.Do(DebugAction::Cancel);assert(f.world.Held()<0&&f.world.entries[slot].rounds==2&&f.Total()==8);
    for(unsigned i=0;i<2;++i){f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);}
    assert(f.snapshot.nativeCount==4&&f.snapshot.reserve==2&&f.Total()==8);
    assert(f.world.Nearest(17,f.world.entries[slot].pose.position,{0,0,1})<0);
    f.world.Recycle(f.world.entries[slot].returnAt,[&](unsigned ammo,int rounds){assert(ammo==123&&rounds==2);f.snapshot.reserve+=rounds;return true;});
    f.Do(DebugAction::TakeMagazine);
    assert(f.world.Held()==slot&&f.output.heldMagRounds==1&&f.snapshot.reserve==3);
    f.Do(DebugAction::InsertMagazine);
    assert(f.snapshot.nativeCount==5&&f.world.Held()<0&&f.Total()==8);

    Fixture low(17,Mechanism::Revolver);low.snapshot.reserve=1;low.Tick();low.Do(DebugAction::Eject);
    low.Do(DebugAction::TakeMagazine);assert(low.output.heldMagRounds==1&&low.snapshot.reserve==0);
    low.Do(DebugAction::InsertMagazine);assert(low.snapshot.nativeCount==1&&low.Total()==1);
}
void RecycleDroppedRevolverRounds(){
    Fixture f(18,Mechanism::Revolver);
    f.Do(DebugAction::Eject);
    f.Do(DebugAction::TakeMagazine);
    const auto slot=f.world.Held();
    f.Do(DebugAction::Cancel,false);
    assert(f.world.Held()==slot&&f.snapshot.reserve==6);
    f.world.MoveHeld({{.3f,1.2f,.5f}});
    const auto now=f.input.timeMs+20;
    f.world.LeaveWeapon(now);
    assert(f.world.Held()<0&&f.world.entries[slot].Visible(now)&&f.Total()==8);
    assert(f.world.Nearest(18,{.3f,1.2f,.5f},{0,0,1})<0);
    f.world.Advance(now+50,[](Vec3,Vec3 to){return to.y>=1.19f;});
    const auto expires=now+300;
    assert(f.world.entries[slot].resting&&f.world.entries[slot].Visible(expires-1)&&!f.world.entries[slot].Visible(expires));
    int requests=0;
    auto credit=[&](unsigned ammo,int rounds){
        assert(ammo==123&&rounds==2);
        if(++requests==1)return false;
        f.snapshot.reserve+=rounds;return true;
    };
    f.world.Recycle(expires-1,credit);assert(requests==0);
    f.world.Recycle(expires,credit);assert(requests==1&&f.snapshot.reserve==6&&!f.world.entries[slot].Visible(expires));
    f.world.Recycle(expires+249,credit);assert(requests==1);
    f.world.Recycle(expires+250,credit);assert(requests==2&&!f.world.entries[slot].live&&f.snapshot.reserve==8);
    f.world.Recycle(expires+500,credit);assert(requests==2&&f.Total()==8);
}
void ReceiverLatch(){
    Fixture f(7,Mechanism::Internal);f.Do(DebugAction::TakeMagazine);f.ArmHeld();
    f.input.offhand.forward={0,0,-1}; // Shell points opposite the well: tube loading must remain usable.
    f.input.offhand.position=f.input.magWell.position;f.input.offhand.position.z+=.06f;
    for(unsigned i=0;i<10;++i)f.Tick();
    assert(f.output.magazineLatched&&f.output.holdingMagazine&&f.snapshot.nativeCount==0&&f.Total()==8);
    f.input.gripDown=false;f.Tick();assert(!f.output.holdingMagazine&&!f.output.magazineLatched&&f.world.Held()<0&&f.snapshot.nativeCount==1&&f.Total()==8);
}
void RejectionsAndCapacity(){
    Fixture f(7,Mechanism::Internal);f.Do(DebugAction::TakeMagazine,false);f.Tick();
    assert(f.snapshot.reserve==8&&!f.output.holdingMagazine&&f.world.Held()<0&&f.Total()==8);
    for(auto& e:f.world.entries){e.live=true;e.type=7;}
    f.Do(DebugAction::TakeMagazine);f.Tick();assert(f.snapshot.reserve==8&&!f.output.holdingMagazine&&f.world.Held()<0);
    f.world.entries[0]={};f.Do(DebugAction::TakeMagazine);assert(f.world.Held()==0&&f.snapshot.reserve==7);
    f.world.LeaveWeapon(300);assert(f.world.Held()<0&&f.world.entries[0].live);
    f.world.Reset(10,20);assert(f.world.entries[0].live);f.world.Reset(10,21);assert(!f.world.entries[0].live);
}
void SweptContact(){
    PhysicalCartridges::World world;auto& e=world.entries[0];e.live=true;e.type=7;e.pose.position={0,.3f,0};e.velocity={0,-10,0};e.tick=1;
    world.Advance(51,[](Vec3,Vec3 to){return to.y>=.2f;});
    assert(e.resting&&e.pose.position.y>=.2f&&e.pose.position.y<.22f);
    const auto y=e.pose.position.y;world.Advance(101,[](Vec3,Vec3){return true;});assert(e.pose.position.y==y);
    world.entries[1].live=world.entries[1].held=true;world.entries[1].pose.position.y=1;
    world.Advance(151,[](Vec3,Vec3){assert(false);return true;});assert(world.entries[1].pose.position.y==1);
}
void EjectedRoundUsesNoPhysicalSlot(){
    PhysicalCartridges::World world;
    for(auto& e:world.entries){e.live=true;e.type=7;}
    Output before{},after{};
    after.command.valid=true;after.command.id=4;after.command.worldDelta=1;after.command.ejectedRounds=1;
    assert(world.Prepare(14,before,after,{}));world.Commit(4,true);
    assert(world.Free()==-1&&world.Held()==-1);
    for(const auto& e:world.entries)assert(e.live&&e.type==7);
}
void EmptyManualAction(){
    Fixture f(26,Mechanism::Internal);f.snapshot.nativeCount=1;f.snapshot.chambered=true;f.Tick();
    f.snapshot.nativeCount=0;f.snapshot.chambered=false;f.Tick();assert(f.output.canCycle&&!f.output.fireAllowed);
    const int reserve=f.snapshot.reserve;
    f.Do(DebugAction::PullSlide);assert(f.output.slidePulled&&!f.output.command.valid&&f.snapshot.nativeCount==0);
    f.Do(DebugAction::ReleaseSlide);f.Tick();
    assert(!f.output.slidePulled&&f.output.magRounds==0&&!f.output.chamberRounds&&!f.output.fireAllowed&&
        f.snapshot.nativeCount==0&&f.snapshot.reserve==reserve&&!f.snapshot.chambered);
    // Repeating a dry cycle can animate/eject the last spent case, but cannot
    // create a live shell, consume reserve or underflow the internal tube.
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);f.Tick();
    assert(f.output.magRounds==0&&!f.output.chamberRounds&&f.snapshot.reserve==reserve);
}
void ElevatorFloor(){
    for(float direction:{-1.f,1.f}){
        PhysicalCartridges::World world;ElevatorTransport::Carrier car{9,0x1234,{0,0,0}};
        world.carrier.Update(car,.1,100);auto& e=world.entries[0];e.live=e.resting=true;e.pose.position={0,.005f,0};e.support.Bind(world.carrier);
        auto& held=world.entries[1];held.live=held.held=true;held.pose.position={0,1,0};
        for(unsigned n=1;n<=20;++n){car.position[1]=direction*float(n)*2;
            world.UpdateCarriers(100+n*20,[&](unsigned ref,ElevatorTransport::Carrier& out){assert(ref==9);out=car;return true;});
            world.Advance(100+n*20,[](Vec3,Vec3){assert(false);return true;});
            assert(e.resting&&std::fabs(e.pose.position.y-(car.position[1]/100+.005f))<.0001f);
            assert(held.pose.position.y==1); // Controller owns held rounds.
        }
        world.UpdateCarriers(520,[](unsigned,ElevatorTransport::Carrier&){return false;});
        assert(!e.support.carrier.ref&&!e.resting&&std::fabs(e.velocity.y-direction)<.0001f);
    }
}
}
int main(){Mechanisms();DropPickupStore();RevolverPairAndLastChamber();RecycleDroppedRevolverRounds();ReceiverLatch();RejectionsAndCapacity();SweptContact();EjectedRoundUsesNoPhysicalSlot();EmptyManualAction();ElevatorFloor();
    for(int type:{2,3,4,5,6,7,10,11,12,13,14,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,186})assert(ReloadProfiles::ForType(type).supported);
    std::puts("Physical cartridges PASS: internal/revolver cycles, reserve conservation, drop/regrab/store, failed ACK, finite pool and swept contact.");}
