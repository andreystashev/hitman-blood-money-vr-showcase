#include "physical_magazines.hpp"
#include "loose_rounds.hpp"
#include <cassert>
#include <cstdio>
namespace NativeMagazine {
namespace {struct Record{bool live=false,dropped=false;ReloadGame::Transform pose{};} records[256];unsigned serial=0,registeredThrows=0;std::uintptr_t throwPlayer=0;float launchVelocity[3]{},launchAngular[3]{};bool failCreate=false,failDrop=false;std::uintptr_t scene=1;}
bool Initialize(std::uintptr_t){return true;}
void SetLogger(Logger){}
bool Available(const ReloadGame::Context&,MeshSource){return true;}
std::uintptr_t SceneId(){return scene;}
bool Current(const Model& m){return m.ref&&m.ref<=serial&&records[m.ref].live&&m.scene==scene;}
bool Move(const Model& m,const ReloadGame::Transform& p){if(!Current(m))return false;records[m.ref].pose=p;return true;}
bool Pose(const Model& m,ReloadGame::Transform& p){if(!Current(m))return false;p=records[m.ref].pose;return true;}
bool Create(const ReloadGame::Context&,const ReloadGame::Transform& p,Model& out,MeshSource){if(failCreate)return false;
    ++serial;assert(serial<256);out={serial,serial+100,scene};records[serial]={true,false,p};return true;}
bool Drop(const Model& m,const float*){if(failDrop||!Current(m))return false;records[m.ref].dropped=true;return true;}
bool DropMotion(const Model& m,const float* v,const float* w,float){std::copy(v,v+3,launchVelocity);std::copy(w,w+3,launchAngular);return Drop(m,v);}
bool RegisterThrow(const Model& m,std::uintptr_t player){assert(Current(m)&&records[m.ref].dropped);++registeredThrows;throwPlayer=player;return true;}
bool PrepareDrop(const Model& m){return Current(m);}
bool Suspend(const Model& m){if(!Current(m))return false;records[m.ref].dropped=false;return true;}
bool Destroy(Model& m){if(!Current(m)){m={};return false;}records[m.ref].live=false;m={};return true;}
}
namespace {
struct PairFixture {
    ReloadLogic::Config config{};ReloadLogic::Engine engine;PhysicalMagazines::World world;
    ReloadGame::Context context{};ReloadGame::Transform hand{},well{};
    ReloadLogic::Snapshot native{};ReloadLogic::Input input{};ReloadLogic::Output output{};
    std::uint64_t serial=0;int expectedTotal=26;
    static ReloadLogic::Config Settings(bool refund){ReloadLogic::Config c{};c.physicalMagazines=true;c.pockets.enabled=true;c.refundEjectedMagazines=refund;
        c.guidedMagazineInsertion=c.requireSeatedMagazine=c.releaseToSeat=true;return c;}
    explicit PairFixture(bool refund=false,bool pair=true):config(Settings(refund)),engine(config){
        context.player=0x1230;context.weapon=0x2340;context.weaponRef=77;context.capacity=5;
        native.valid=native.supported=native.gameplay=true;native.generation=1;native.weaponId=77;
        native.capacity=5;native.nativeCount=6;native.chambered=true;native.reserve=20;native.pairedMagazine=native.installedPaired=pair;
        hand.valid=well.valid=true;hand.basis[2]=hand.basis[4]=hand.basis[6]=1;well=hand;input.debugMode=true;Step();
    }
    int Total()const{int total=native.nativeCount+native.reserve;for(const auto& e:world.entries)if(e.model.ref&&!e.fromReserve)total+=e.rounds;
        for(const auto& e:world.installed)if(e.ref)total+=e.rounds;return total;}
    void Step(bool accepted=true){
        const auto before=output;input.frameId=++serial;input.timeMs=serial*10;world.RestoreInstalled(context,native);
        output=engine.Tick(native,input);
        if(output.command.valid){const auto& c=output.command;
            assert(c.count<=native.capacity+int(c.chamber)&&c.count+c.reserve+c.worldDelta==native.nativeCount+native.reserve+c.testGrantedRounds);
            assert(world.Prepare(context,before,output,input,hand,well));
            if(accepted){native.nativeCount=c.count;native.reserve=c.reserve;native.chambered=c.chamber;}
            world.Commit(c.id,accepted);assert(engine.Acknowledge(c.id,accepted));
        }
        assert(Total()==expectedTotal);
    }
    void Do(ReloadLogic::DebugAction action,bool accepted=true){input.debugMode=true;input.debugAction=action;input.debugCommandId=serial+100;Step(accepted);input.debugAction=ReloadLogic::DebugAction::None;}
    void Shoot(unsigned count){assert(native.nativeCount>=int(count));native.nativeCount-=int(count);native.chambered=native.nativeCount>0;
        expectedTotal-=int(count);Step();}
    void Poses(){input.debugMode=false;input.trackingValid=true;input.head.position={0,1.7f,0};
        input.offhand.position={-1,1,1};input.magWell.position={0,1,0};input.slideGrip.position={4,1,0};input.gripDown=false;Step();}
};
void CosmeticMagazinesRefundAndExpire(){
    using namespace ReloadLogic;
    PairFixture f(true,false);
    f.Do(DebugAction::Eject,false);
    assert(f.native.nativeCount==6&&f.native.reserve==20&&!f.world.Count());
    f.Step();f.Do(DebugAction::Eject);
    assert(f.output.command.cosmeticEjection&&f.native.nativeCount==1&&f.native.reserve==25&&f.world.Count()==1);
    const auto prop=f.world.entries[0].model;
    assert(prop.ref&&!f.world.entries[0].rounds&&f.world.Nearest({},100,1)<0);
    f.world.Advance(f.input.timeMs+190,100);
    assert(NativeMagazine::records[prop.ref].dropped);
    f.world.Advance(f.input.timeMs+3000,100);
    assert(!NativeMagazine::Current(prop)&&!f.world.Count());
    f.Do(DebugAction::TakeMagazine);
    assert(f.output.heldFromReserve&&f.output.heldMagRounds==5&&f.native.reserve==25&&f.world.Held()>=0);
    const auto spare=f.world.entries[f.world.Held()].model;
    f.world.LeaveWeapon();
    assert(!NativeMagazine::Current(spare)&&f.world.Held()<0&&f.world.Nearest({},100,1)<0&&f.native.reserve==25);
    ++f.native.generation;f.native.magazinePresent=false;f.Step();
    f.Do(DebugAction::TakeMagazine);f.Do(DebugAction::InsertMagazine);f.Step();
    assert(f.output.otherBankRounds==0&&f.native.reserve==20);
    NativeMagazine::failCreate=true;
    f.Do(DebugAction::Eject);NativeMagazine::failCreate=false;
    assert(f.native.nativeCount==1&&f.native.reserve==25&&!f.world.Count());
}
void ReusePairedMagazineOnce(){
    using namespace ReloadLogic;
    PairFixture f(true);
    f.Shoot(2);f.Do(DebugAction::Eject);
    const auto ref=f.world.entries[0].model.ref;
    assert(f.native.nativeCount==1&&f.native.reserve==23&&f.world.entries[0].reusablePair);
    assert(f.world.Nearest({},100,.2f,false,-1,nullptr,true)==0);
    f.Poses();f.input.gripDown=true;f.input.worldMagazine=1;f.input.worldPaired=f.input.worldReusablePair=true;
    f.input.worldSide=1;f.input.worldMagazineDistance=.03f;f.Step();
    assert(f.world.Held()==0&&f.world.entries[0].model.ref==ref&&f.output.heldFromReserve&&f.output.heldSide==1);
    assert(f.output.heldBanks[0]==0&&f.output.heldBanks[1]==5&&f.native.reserve==23);
    f.input.worldMagazine=0;
    for(float x:{-.12f,.12f,-.1f,.1f}){f.input.offhand.position={x,1,0};f.Step();assert(f.output.heldSide==1);}
    f.Do(DebugAction::InsertMagazine);f.Step();
    assert(f.output.magazineSide==1&&f.output.magRounds==5&&!f.output.otherBankRounds&&f.native.reserve==18);
    f.Shoot(1);f.Do(DebugAction::Eject);
    assert(f.native.reserve==22&&f.world.Nearest({},100,.2f,false,-1,nullptr,true)<0);
    f.Do(DebugAction::TakeMagazine);
    assert(f.output.heldSide==0&&f.output.heldBanks[0]==5&&!f.output.heldBanks[1]);
    f.Do(DebugAction::InsertMagazine);f.Step();
    assert(f.output.magazineSide==0&&f.native.reserve==17);
    PairFixture miss(true);miss.Do(DebugAction::Eject);
    miss.world.Advance(miss.input.timeMs+1200,100);
    assert(miss.world.Nearest({},100,.2f,false,-1,nullptr,true)<0&&miss.native.reserve==25);
    miss.world.Advance(miss.input.timeMs+3000,100);
    assert(miss.world.Count()==0&&miss.native.reserve==25);
}
void PairedMagazineTransactions(){
    using namespace ReloadLogic;
    PairFixture f;assert(f.output.magRounds==5&&f.output.otherBankRounds==0); // No free spare on an already-loaded gun.
    f.Do(DebugAction::Eject);f.Do(DebugAction::TakeMagazine);
    assert(f.output.heldPaired&&f.output.heldMagRounds==10&&f.output.heldBanks[0]==5&&f.output.heldBanks[1]==5&&f.native.reserve==10);
    f.Do(DebugAction::InsertMagazine,false);f.Step();
    assert(f.output.holdingMagazine&&f.output.heldMagRounds==10&&f.world.Held()>=0&&f.native.nativeCount==1);
    f.Do(DebugAction::InsertMagazine);f.Step();assert(f.output.magRounds==5&&f.output.otherBankRounds==5&&f.native.nativeCount==6);
    // Native count remains one bank + chamber. The other bank is conserved
    // in the exact weapon journal through pause/generation/weapon changes.
    auto restore=f.native;restore.parkedMagazineRounds=0;f.world.LeaveWeapon();f.world.RestoreInstalled(f.context,restore);
    assert(restore.parkedMagazineRounds==5&&restore.installedMagazineSide==0);
    auto other=f.context;other.weaponRef++;other.weapon+=16;auto foreign=f.native;foreign.parkedMagazineRounds=0;
    f.world.RestoreInstalled(other,foreign);assert(foreign.parkedMagazineRounds==0);
    ++f.native.generation;f.engine.Reset();f.Step();assert(f.output.otherBankRounds==5&&f.output.magRounds==5);
    f.native.supported=false;f.Step();assert(!f.output.valid&&f.Total()==f.expectedTotal);
    f.native.supported=true;f.Step();assert(f.output.otherBankRounds==5&&f.output.magazineSide==0); // Inspection gap restores journal.
    f.Shoot(6);assert(!f.output.fireAllowed&&f.native.nativeCount==0&&f.output.otherBankRounds==5);
    f.Do(DebugAction::Eject);assert(f.native.nativeCount==0&&f.output.command.worldDelta==0);
    int pair=-1;for(unsigned i=0;i<PhysicalMagazines::World::Capacity;++i)if(f.world.entries[i].model.ref&&f.world.entries[i].banks[1]==5)pair=int(i);
    assert(pair>=0&&f.world.entries[pair].rounds==5&&f.world.entries[pair].banks[0]==0);
    f.Poses();f.input.gripDown=true;f.input.worldMagazine=unsigned(pair+1);f.input.worldRounds=5;
    f.input.worldPaired=true;f.input.worldSide=f.world.entries[pair].preferredSide;
    f.input.worldBanks[0]=0;f.input.worldBanks[1]=5;f.input.worldMagazineDistance=.1f;f.Step();
    assert(f.output.holdingMagazine&&f.output.heldBanks[1]==5);f.input.worldMagazine=0;
    f.input.magazineTipOverride=f.input.alternateMagazineTipValid=true;f.input.magazineTipOffset={0,0,.05f};
    f.input.alternateMagazineTipOffset={.04f,0,.05f};f.input.offhand.position={-.04f,1,-.05f};
    for(unsigned i=0;i<15;++i)f.Step();assert(f.output.magazineLatched&&f.output.heldSide==1);
    f.input.gripDown=false;f.Step();assert(f.output.magInserted&&f.output.magazineSide==1&&f.output.magRounds==5&&f.output.otherBankRounds==0);
    f.Do(DebugAction::PullSlide);f.Do(DebugAction::ReleaseSlide);f.Step();assert(f.output.fireAllowed&&f.native.nativeCount==5);
    f.Shoot(5);assert(f.native.nativeCount==0&&!f.output.fireAllowed&&f.output.otherBankRounds==0);
    // A fresh pair can be stored directly from the hand; both banks return
    // exactly once, with the same explicit Store command used by singles.
    PairFixture store;store.Do(DebugAction::Eject);store.Do(DebugAction::TakeMagazine);store.Poses();
    store.input.gripDown=true;store.input.ammoStorePressed=true;store.Step();
    assert(!store.output.holdingMagazine&&store.native.reserve==20&&store.world.Held()<0);
    store.Step();assert(store.native.reserve==20);
    PhysicalMagazines::World recycled;
    for(unsigned i=0;i<PhysicalMagazines::World::Capacity;++i)recycled.installed[i].ref=i+100;
    assert(recycled.InstalledSlot(f.context,true)==0); // Empty ejected receipts are reusable.
    for(auto& receipt:recycled.installed){receipt.paired=true;receipt.rounds=1;}
    assert(recycled.InstalledSlot(f.context,true)<0); // Funded receipts are never evicted.
}
}
int main(){
    CosmeticMagazinesRefundAndExpire();
    ReusePairedMagazineOnce();
    PairedMagazineTransactions();
    {
        PhysicalMagazines::World flight;ReloadGame::Context ctx;ctx.capacity=60;
        ReloadGame::Transform pose{},hand{};pose.valid=hand.valid=true;
        pose.basis[0]=pose.basis[4]=pose.basis[8]=1;hand=pose;pose.position[0]=14;
        auto& e=flight.entries[0];assert(NativeMagazine::Create(ctx,pose,e.model));e.ejecting=true;e.rounds=23;e.capacity=60;
        const ReloadLogic::Vec3 origin{},away{0,0,-1};assert(flight.Nearest(origin,100,1.25f,false,-1,&away)==0);
        ReloadLogic::Output before{},after{};before.magInserted=after.magInserted=true;after.holdingMagazine=true;after.heldMagRounds=23;
        after.command.valid=true;after.command.id=12345;after.command.worldMagazine=1;
        assert(flight.Prepare(ctx,before,after,{},hand,pose));flight.Commit(12345,true);
        assert(flight.Held()==0&&!flight.entries[0].ejecting&&flight.entries[0].rounds==23);
    }
    {
        PhysicalMagazines::World toss;ReloadGame::Context ctx;ctx.capacity=7;ctx.player=0x1230;
        ReloadGame::Transform hand{};hand.valid=true;hand.basis[2]=hand.basis[4]=hand.basis[6]=1;
        auto& held=toss.entries[0];assert(NativeMagazine::Create(ctx,hand,held.model));held.held=true;held.rounds=3;
        for(unsigned t=100;t<=160;t+=10){hand.position[0]=float(t-100)*.15f;const float angle=float(t-100)*.01f;
            hand.basis[2]=hand.basis[6]=std::cos(angle);hand.basis[0]=-std::sin(angle);hand.basis[8]=std::sin(angle);toss.MoveHeld(hand,t,100);}
        ReloadLogic::Output before{},after{};before.holdingMagazine=true;before.heldMagRounds=3;
        after.command.valid=true;after.command.id=190;ReloadLogic::Input in;in.timeMs=160;
        const auto registrations=NativeMagazine::registeredThrows;
        assert(toss.Prepare(ctx,before,after,in,hand,hand));toss.Commit(190,true);
        assert(NativeMagazine::launchVelocity[0]>320&&std::fabs(NativeMagazine::launchAngular[1])>9);
        assert(NativeMagazine::registeredThrows==registrations+1&&NativeMagazine::throwPlayer==ctx.player);
    }
    for(unsigned outcome=0;outcome<4;++outcome){
        // A still-hand placement, rejected transaction, failed physical drop
        // and inventory store must never register a gravity-assisted flight.
        PhysicalMagazines::World world;ReloadGame::Context ctx;ctx.capacity=7;ctx.player=0x5670;
        ReloadGame::Transform hand{};hand.valid=true;hand.basis[0]=hand.basis[4]=hand.basis[8]=1;
        auto& held=world.entries[0];assert(NativeMagazine::Create(ctx,hand,held.model));held.held=true;held.rounds=0;
        for(unsigned t=100;t<=160;t+=10){hand.position[1]=outcome?float(t-100)*.15f:0;world.MoveHeld(hand,t,100);}
        ReloadLogic::Output before{},after{};before.holdingMagazine=true;
        after.command.valid=true;after.command.id=200+outcome;after.command.stowMagazine=outcome==3;
        ReloadLogic::Input in;in.timeMs=160;const auto registrations=NativeMagazine::registeredThrows;
        assert(world.Prepare(ctx,before,after,in,hand,hand));NativeMagazine::failDrop=outcome==2;
        world.Commit(after.command.id,outcome!=1);NativeMagazine::failDrop=false;
        assert(NativeMagazine::registeredThrows==registrations);
        if(!outcome)assert(NativeMagazine::launchVelocity[0]==0&&NativeMagazine::launchVelocity[1]==0&&NativeMagazine::launchVelocity[2]==0);
    }
    {
        ThrowMotion::History motion;for(unsigned t=0;t<=100;t+=10)motion.Add(1+t*.001,{0,float(t)*.001f,0});
        MagazineMotion::ThrowConfig config;auto assisted=MagazineMotion::Launch(motion,1.1,config);
        assert(std::fabs(assisted.y-2.31f)<.001f); // Same 2.2 gain and 1.05 upward assistance as ordinary weapons.
        config.gain=3;config.upwardGain=2;config.maximum=4;
        assert(std::fabs(MagazineMotion::Launch(motion,1.1,config).y-4)<.001f);
        config.enabled=false;assert(MagazineMotion::Launch(motion,1.1,config).y==0);
        config.enabled=true;assert(MagazineMotion::Launch(motion,1.3,config).y==0); // Stale pose cannot launch.
    }
    using namespace ReloadLogic;
    {
        PhysicalMagazines::World focus;ReloadGame::Context ctx{};ReloadGame::Transform pose{};pose.valid=true;
        pose.position[0]=25;pose.position[2]=40;assert(NativeMagazine::Create(ctx,pose,focus.entries[0].model));
        pose.position[0]=0;pose.position[2]=110;assert(NativeMagazine::Create(ctx,pose,focus.entries[1].model));
        const Vec3 origin{},forward{0,0,1};
        assert(focus.Nearest(origin,100,1.25f,false,-1,&forward)==0);
        assert(focus.Nearest(origin,100,.35f,false,-1,&forward)==-1);
        const Vec3 away{0,0,-1};assert(focus.Nearest(origin,100,1.25f,false,-1,&away)==-1);
    }
    {
        PhysicalMagazines::World caught;ReloadGame::Context ctx;ctx.capacity=30;ReloadGame::Transform hand{},well{};hand.valid=well.valid=true;
        Input in;Output before,after;before.magInserted=true;before.magRounds=12;
        after.holdingMagazine=true;after.heldMagRounds=12;after.command.valid=true;after.command.id=990;after.command.worldDelta=12;
        assert(caught.Prepare(ctx,before,after,in,hand,well));caught.Commit(990,true);
        const int held=caught.Held();assert(held>=0&&caught.entries[held].rounds==12&&!caught.entries[held].ejecting&&!NativeMagazine::records[caught.entries[held].model.ref].dropped);
        before=after;after={};after.magInserted=true;after.command.valid=true;after.command.id=991;after.command.worldDelta=-12;in.timeMs=100;
        assert(caught.Prepare(ctx,before,after,in,hand,well,nullptr,true));caught.Commit(991,true);assert(caught.seating.ref&&caught.Held()<0);
        caught.Seat(well,320);assert(!caught.seating.ref);
    }
    PhysicalMagazines::World world;ReloadGame::Context c{};c.capacity=7;ReloadGame::Transform hand{},well{};hand.valid=well.valid=true;
    hand.position[1]=150;well.position[1]=140;
    hand.basis[0]=hand.basis[4]=hand.basis[8]=1;well.basis[0]=well.basis[4]=well.basis[8]=1;
    Input input;Output before,after;before.magInserted=true;before.magRounds=3;
    after.magInserted=false;after.command.valid=true;after.command.id=1;after.command.worldDelta=3;
    NativeMagazine::failCreate=true;assert(!world.Prepare(c,before,after,input,hand,well)&&!world.Count());
    NativeMagazine::failCreate=false;assert(world.Prepare(c,before,after,input,hand,well));
    const auto rejected=world.pending.next.model;world.Commit(2,true);assert(!world.Count()); // unrelated ack
    world.Commit(1,false);assert(!NativeMagazine::Current(rejected)&&!world.Count());
    after.command.id=2;assert(world.Prepare(c,before,after,input,hand,well));world.Commit(2,true);
    assert(world.Count()==1&&world.entries[0].rounds==3&&world.entries[0].ejecting);
    assert(!world.entries[0].replacement&&world.entries[0].capacity==7);
    world.Advance(90,100);ReloadGame::Transform moving{};NativeMagazine::Pose(world.entries[0].model,moving);
    assert(moving.position[2]==well.position[2]-4.5f&&!NativeMagazine::records[world.entries[0].model.ref].dropped);
    assert(world.Nearest({0,1.4f,0},100,.12f)==0); // A nearby hand can catch it while emerging.
    world.Advance(200,100);assert(!world.entries[0].ejecting&&NativeMagazine::records[world.entries[0].model.ref].dropped);
    // Reset fixture placement after the animated 9 cm extraction.
    NativeMagazine::Move(world.entries[0].model,well);
    world.Commit(2,true);assert(world.Count()==1); // repeated ack cannot duplicate
    assert(world.Nearest({0,1.4f,0},100,.12f)==0);
    world.entries[0].model.halfExtents[1]=5;
    assert(world.Nearest({0,1.56f,0},100,.12f)==0); // 11 cm from the mesh surface, 16 from pivot.
    assert(world.Nearest({0,1.59f,0},100,.12f)<0);
    assert(world.Nearest({4,1.4f,0},100,.18f)<0);
    assert(world.Nearest({4,1.4f,0},100,5.f)==0); // The configurable test reach can select at 4 metres.
    // Pickup keeps the exact floor object, texture and draw entry. Rejected
    // ammo CAS restores its original floor pose and physics.
    input.worldMagazine=1;input.worldRounds=3;before=after;after.holdingMagazine=true;after.heldMagRounds=3;
    after.command.id=3;after.command.worldDelta=0;
    after.command.worldMagazine=1;
    const auto floor=world.entries[0].model;assert(world.Prepare(c,before,after,input,hand,well));
    world.Commit(3,false);assert(NativeMagazine::Current(floor)&&world.Count()==1);
    assert(NativeMagazine::records[floor.ref].dropped&&NativeMagazine::records[floor.ref].pose.position[1]==well.position[1]);
    const auto beforePickup=NativeMagazine::serial;NativeMagazine::failCreate=true;
    after.command.id=4;assert(world.Prepare(c,before,after,input,hand,well));world.Commit(4,true);
    assert(NativeMagazine::Current(floor)&&world.Count()==1&&world.Held()>=0&&world.entries[world.Held()].model.ref==floor.ref);
    assert(NativeMagazine::serial==beforePickup&&!NativeMagazine::records[floor.ref].dropped);NativeMagazine::failCreate=false;
    assert(!world.entries[world.Held()].replacement&&world.entries[world.Held()].capacity==7);
    world.MoveHeld(hand);assert(world.Nearest({0,1.5f,0},100,.12f)<0);
    before=after;after.holdingMagazine=false;after.magInserted=true;after.command.id=5;after.command.worldDelta=-3;
    after.command.worldMagazine=0;
    assert(world.Prepare(c,before,after,input,hand,well));world.Commit(5,false);assert(world.Held()>=0&&world.Count()==1);
    after.command.id=6;assert(world.Prepare(c,before,after,input,hand,well));world.Commit(6,true);assert(!world.Count());
    // A loaded weapon recovers only the floor magazine's remaining rounds.
    before={};before.magInserted=true;before.magRounds=3;after={};after.command={};
    after.command.valid=true;after.command.id=7;after.command.worldDelta=3;input={};
    assert(world.Prepare(c,before,after,input,hand,well));world.Commit(7,true);
    before.magInserted=after.magInserted=true;before.holdingMagazine=after.holdingMagazine=false;
    input.worldMagazine=1;input.worldRounds=3;after.command.id=8;after.command.worldDelta=-2;
    after.command.worldMagazine=1;
    assert(!world.Prepare(c,before,after,input,hand,well)&&world.Count()==1); // forged round count
    after.command.worldDelta=-3;assert(world.Prepare(c,before,after,input,hand,well));world.Commit(8,true);assert(!world.Count());
    assert(!world.Prepare(c,before,after,input,hand,well)); // consumed ref cannot recover twice
    // A pause/weapon change drops the held physical magazine with its ammo;
    // floor entries have no age-based expiration or automatic inventory refund.
    before={};before.magInserted=false;after={};after.holdingMagazine=true;after.heldMagRounds=7;
    after.command.valid=true;after.command.id=9;after.command.worldDelta=7;input={};
    assert(world.Prepare(c,before,after,input,hand,well));world.Commit(9,true);world.LeaveWeapon();
    assert(world.Held()<0&&world.Count()==1&&world.entries[0].rounds==7);
    for(int i=0;i<1000;++i)world.Refresh();assert(world.Count()==1);
    ++NativeMagazine::scene;world.Refresh();assert(!world.Count());
    c.capacity=7;before={};after={};after.command.valid=true;after.command.id=10;
    after.command.floorMagazine=true;after.command.floorRounds=7;after.command.worldDelta=7;
    ReloadGame::Transform floorPose=well;floorPose.position[0]=50;floorPose.position[1]=16;
    assert(world.Prepare(c,before,after,input,hand,well,&floorPose));world.Commit(10,false);assert(!world.Count());
    after.command.id=11;assert(world.Prepare(c,before,after,input,hand,well,&floorPose));world.Commit(11,true);
    assert(world.Count()==1&&world.Held()<0&&world.entries[0].rounds==7);
    assert(world.entries[0].replacement&&world.entries[0].capacity==7);
    ReloadGame::Transform p{};assert(NativeMagazine::Pose(world.entries[0].model,p)&&p.position[0]==50&&p.position[1]==16);
    assert(NativeMagazine::records[world.entries[0].model.ref].dropped);
    {
        PhysicalMagazines::World selection;auto emptyPose=floorPose,loadedPose=floorPose;
        emptyPose.position[0]=50;loadedPose.position[0]=100;emptyPose.position[1]=loadedPose.position[1]=0;
        assert(NativeMagazine::Create(c,emptyPose,selection.entries[0].model));
        assert(NativeMagazine::Create(c,loadedPose,selection.entries[1].model));selection.entries[1].rounds=7;
        assert(selection.Nearest({0,0,0},100,5)==0);
        assert(selection.Nearest({0,0,0},100,5,true)==1); // Remote test grab finds the full replacement.
        assert(selection.Nearest({.5f,0,0},100,5,true)==0); // Empty clip remains pickable by hand.
        assert(selection.Nearest({0,0,0},100,.4f,true)<0); // Preference cannot extend pickup range.
        // Two OBBs can both contain the hand: use the closest centre instead
        // of permanently selecting the first enumerated magazine.
        selection.entries[0].model.halfExtents[0]=selection.entries[1].model.halfExtents[0]=100;
        assert(selection.Nearest({.95f,0,0},100,.3f)==1);
        assert(selection.Nearest({.55f,0,0},100,.3f)==0);
    }
    after.command={};after.command.valid=true;after.command.id=12;after.command.ejectedRounds=1;after.command.worldDelta=1;
    assert(world.Prepare(c,before,after,input,hand,well));world.Commit(12,true);assert(world.Count()==1); // A live round is not a magazine.
    LooseRounds::World rounds;ReloadLogic::Pose round{};round.position={-52,1,-14};
    rounds.Spawn(round,{1,.6f,0},0,100);ReloadLogic::Pose flight{},landed{};
    assert(rounds.Pose(0,200,flight)&&flight.position.x>-52&&flight.position.y>.9f);
    assert(rounds.Pose(0,650,landed)&&landed.position.y==.005f);
    assert(rounds.Pose(0,800,flight)&&flight.position.x==landed.position.x&&flight.position.y==landed.position.y);
    assert(!rounds.Pose(0,1600,flight));
    rounds.Clear();assert(!rounds.Pose(0,30000,flight));
    {
        PhysicalMagazines::World seating;ReloadLogic::Output empty{},held{},inserted{};
        held.holdingMagazine=true;held.heldMagRounds=7;held.command.valid=true;held.command.id=100;held.command.worldDelta=7;
        ReloadGame::Transform start=hand,target=well;start.position[1]=-10;target.position[1]=0;
        start.basis[0]=-1;start.basis[8]=-1; // Half-turn roll must remain a full rigid model during seating.
        input={};input.timeMs=100;input.magWell.forward=ReloadGrip::Unit({.26f,1,0});
        assert(seating.Prepare(c,empty,held,input,start,target));seating.Commit(100,true);
        inserted.magInserted=true;inserted.command.valid=true;inserted.command.id=101;inserted.command.worldDelta=-7;
        assert(seating.Prepare(c,held,inserted,input,start,target,nullptr,true));seating.Commit(101,false);
        assert(seating.Held()>=0&&!seating.seating.ref); // CAS rejection leaves the physical magazine in hand.
        inserted.command.id=102;assert(seating.Prepare(c,held,inserted,input,start,target,nullptr,true));seating.Commit(102,true);
        assert(seating.Held()<0&&seating.Count()==0&&seating.seating.ref);
        seating.Seat(target,100);assert(NativeMagazine::Pose(seating.seating,p)&&p.position[1]==-10&&p.basis[0]==-1);
        target.position[0]+=25;seating.Seat(target,126);assert(NativeMagazine::Pose(seating.seating,p));
        assert(std::fabs(p.basis[0])<.04f&&std::fabs(p.basis[2])>.998f);
        for(unsigned row=0;row<3;++row){float n=0;for(unsigned a=0;a<3;++a)n+=p.basis[row*3+a]*p.basis[row*3+a];assert(std::fabs(n-1)<.001f);}
        seating.Seat(target,180);assert(NativeMagazine::Pose(seating.seating,p)&&p.position[1]<0);
        assert(std::fabs(p.position[0]-target.position[0]-.26f*p.position[1])<.001f&&p.basis[0]==target.basis[0]);
        seating.Seat(target,260);assert(!seating.seating.ref); // Source gun clip replaces the cosmetic clone after seating.
    }
    {
        // Carry a spare while a magazine is still in the pistol. Releasing
        // outside storage drops this exact spare; it cannot seat/disappear.
        PhysicalMagazines::World carry;Output loaded{},held{},released{};loaded.magInserted=true;
        held=loaded;held.holdingMagazine=true;held.heldMagRounds=4;held.command.valid=true;held.command.id=200;held.command.worldDelta=4;
        Input in{};assert(carry.Prepare(c,loaded,held,in,hand,well));carry.Commit(200,true);
        const auto ref=carry.entries[carry.Held()].model.ref;
        released=loaded;released.command.valid=true;released.command.id=201;released.command.worldDelta=0;
        assert(carry.Prepare(c,held,released,in,hand,well,nullptr,true));assert(!carry.pending.remove&&carry.pending.drop);carry.Commit(201,true);
        assert(carry.Count()==1&&carry.entries[0].model.ref==ref&&NativeMagazine::records[ref].dropped);
        held.command.id=202;held.command.worldDelta=0;held.command.worldMagazine=1;
        assert(carry.Prepare(c,released,held,in,hand,well));carry.Commit(202,true);
        released.command.id=203;released.command.stowMagazine=true;released.command.worldDelta=-4;
        assert(carry.Prepare(c,held,released,in,hand,well,nullptr,true));assert(carry.pending.remove&&!carry.pending.seat);
        carry.Commit(203,false);assert(carry.Held()>=0&&NativeMagazine::Current(carry.entries[0].model));
        released.command.id=204;assert(carry.Prepare(c,held,released,in,hand,well,nullptr,true));carry.Commit(204,true);assert(!carry.Count()&&!carry.seating.ref);
        MagazineMotion::Landing landing;assert(!landing.Tick(1000,1,true));
        assert(!landing.Tick(1020,.98f,true));assert(!landing.Tick(1040,.95f,true));
        assert(landing.Tick(1060,.95f,true)>0);assert(!landing.Tick(1080,.95f,true));
        landing.Tick(1100,.8f,false);assert(!landing.Tick(1120,1.5f,true)); // Held-hand motion is not an impact.
    }
    std::puts("Physical magazine journal PASS: clone failure, CAS rollback, exact rounds, extraction/pickup/insert, repeated ack, persistence and scene invalidation.");
}
