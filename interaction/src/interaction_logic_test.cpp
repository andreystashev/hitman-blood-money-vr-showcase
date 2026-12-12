#include "interaction_logic.hpp"
#include "../../src/interaction_focus.hpp"
#include "../../src/shoulder_zone.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <initializer_list>

using namespace InteractionLogic;
namespace {
Item Small(std::uint32_t ref,Vec3 position){
    Item item{};item.ref=ref;item.position=position;item.pickable=true;item.stowable=true;return item;
}
struct Fixture {
    Engine engine{};
    Snapshot native{};
    Input input{};
    Output output{};
    Fixture(bool storage=true):engine([&]{Config c;c.chestStorageEnabled=storage;return c;}()){
        native.valid=native.gameplay=true;native.generation=1;native.playerId=47;
        input.focused=input.trackingValid=true;
        input.hand[Left].position={-0.35f,0,0};input.hand[Right].position={0.35f,0,0};
    }
    Item& Add(std::uint32_t ref,int hand){
        assert(native.candidateCount<MaxCandidates);
        auto& item=native.candidates[native.candidateCount++];item=Small(ref,input.hand[hand].position);return item;
    }
    Output Tick(){++input.frameId;input.sampleTimeMs+=16;output=engine.Tick(native,input);return output;}
    Command Grip(int hand,bool down){input.gripDown[hand]=down;return Tick().command;}
    void Apply(const Command& command){
        assert(command.valid&&command.generation==native.generation&&command.playerId==native.playerId);
        assert(command.expectedHandRef[0]==native.hand[0].ref&&command.expectedHandRef[1]==native.hand[1].ref);
        if(command.kind==CommandKind::Pickup){
            bool found=false;
            for(std::size_t i=0;i<native.candidateCount&&i<MaxCandidates;++i)
                if(native.candidates[i].ref==command.ref){native.hand[command.hand]=native.candidates[i];found=true;break;}
            assert(found);
        }else if(command.kind==CommandKind::Transfer){
            assert(native.hand[1-command.hand].ref==command.ref);
            native.hand[command.hand]=native.hand[1-command.hand];native.hand[1-command.hand]={};
        }else {
            assert(native.hand[command.hand].ref==command.ref);native.hand[command.hand]={};
        }
    }
    void Commit(const Command& command,bool accepted=true){
        if(accepted)Apply(command);
        assert(engine.Acknowledge(command.id,accepted));
    }
    void Pick(int hand,std::uint32_t ref,bool weapon=false){
        Add(ref,hand).weapon=weapon;Tick();const auto command=Grip(hand,true);
        assert(command.kind==CommandKind::Pickup&&command.hand==hand&&command.ref==ref);
        Commit(command);const auto result=Tick();
        assert(result.hand[hand].state==State::Held&&result.hand[hand].controlled&&!result.pending);
    }
    void Chest(int hand){input.hand[hand].position=Tick().chestCenter;for(int i=0;i<20;++i)Tick();}
};

void MenuPickupUsesPhysicalGrip(){
    for(int h:{Left,Right})for(bool grip:{false,true}){
        Fixture f(false);auto& item=f.Add(21000+h,h);item.position={0,0,1.8f};f.Tick();
        assert(!f.engine.Preview(h,f.native,f.input));
        f.input.gripDown[h]=grip;
        const auto command=f.engine.PickupFromMenu(f.native,f.input,item,h);
        assert(command.valid&&command.kind==CommandKind::Pickup&&command.hand==h);
        assert(!f.engine.PickupFromMenu(f.native,f.input,item,1-h).valid); // One pending acquisition.
        f.Commit(command);
        auto next=f.Tick();
        assert(grip?!next.command.valid:next.command.kind==CommandKind::Drop);
        if(grip){next=f.Grip(h,false).valid?f.output:f.Tick();assert(next.command.kind==CommandKind::Drop);}
    }
    Fixture f;auto& item=f.Add(22000,Left);f.Tick();f.input.focused=false;
    assert(!f.engine.PickupFromMenu(f.native,f.input,item,Left).valid);
    f.input.focused=true;f.native.generation++;
    assert(!f.engine.PickupFromMenu(f.native,f.input,item,Left).valid);
}
void ChestStorageDisabledByDefault(){
    assert(!Config{}.chestStorageEnabled);
    Fixture f(false);f.Pick(Right,87);f.Chest(Right);
    for(int i=0;i<100;++i)assert(!f.Tick().hand[Right].stowReady);
    assert(f.Grip(Right,false).kind==CommandKind::Drop);
}
void ShoulderStow(){
    const float head[]{0,1.68f,0},behind[]{.24f,1.56f,.23f},front[]{.24f,1.56f,-.23f};
    Vec3 point{};
    assert(ShoulderZone::Relative(head,behind,0,point)&&ShoulderZone::StowReach(point));
    assert(ShoulderZone::Relative(head,front,0,point)&&!ShoulderZone::StowReach(point));
    const float turned[]{.23f,1.56f,-.24f};
    assert(ShoulderZone::Relative(head,turned,1.5707963f,point)&&ShoulderZone::StowReach(point));
    for(bool shoulder:{false,true})for(bool occluded:{false,true}){
        Fixture f;
        auto& rifle=f.Add(799,Right);rifle.weapon=rifle.twoHanded=rifle.shoulderItem=true;rifle.stowable=false;
        f.Tick();f.Commit(f.Grip(Right,true));f.Tick();
        f.input.behindHead[Right]=shoulder;f.input.earSlot[Right]=shoulder?Left:-1;f.input.freshGrip[Right]=true;
        f.input.handValid[Right]=!occluded;
        const auto release=f.Grip(Right,false);
        assert(release.kind==(shoulder?CommandKind::Stow:CommandKind::Drop)&&release.holsterSlot==(shoulder?Left:-1));
    }
    for(int h:{Left,Right}){
        Fixture f(false);f.Pick(h,800+h,true);
        f.input.legacyStorageFull=true;
        f.input.behindHead[h]=true;f.input.earSlot[h]=h;
        const auto stow=f.Grip(h,false);
        assert(stow.kind==CommandKind::Stow&&stow.animateStow&&stow.storagePocket==-1&&stow.holsterSlot==h);
        assert(!f.Tick().command.valid);f.Commit(stow);
        f.native.holstered[h]=Small(800+h,{0,0,0});
        f.native.candidateCount=0;
        assert(f.Tick().hand[h].state==State::Empty&&!f.output.command.valid);
        f.input.earSlot[h]=-1;
        assert(!f.Grip(h,true).valid);
        f.input.earSlot[h]=h;
        assert(!f.Tick().command.valid); // Entering with an already held Grip doesn't draw.
        assert(!f.Grip(h,false).valid);
        const auto draw=f.Grip(h,true);
        assert(draw.kind==CommandKind::Pickup&&draw.ref==800u+unsigned(h)&&draw.hand==h);
    }
    for(bool force:{false,true}){
        Fixture f(false);
        f.native.hand[Right]=Small(61,f.input.hand[Right].position);
        f.native.hand[Right].stowable=force;
        f.Grip(Right,true);f.input.behindHead[Right]=true;f.input.forceDrop[Right]=force;
        const auto drop=f.Grip(Right,false);assert(drop.kind==CommandKind::Drop&&!drop.animateStow);
    }
    ShoulderZone::StowContact contact;
    assert(contact.Resolve(43,50,true,true));
    assert(contact.Resolve(43,240,false,false));
    assert(!contact.Resolve(43,291,false,false));
    assert(contact.Resolve(43,300,true,true)&&!contact.Resolve(44,301,false,false));
    assert(ShoulderZone::StowReach(Vec3{.39f,.12f,.19f})&&!ShoulderZone::StowReach(Vec3{.13f,-.22f,-.18f}));
    assert(ShoulderZone::StowReach(Vec3{.10f,.21f,.15f})&&!ShoulderZone::StowReach(Vec3{.10f,-.32f,.18f},true));
    assert(!ShoulderZone::StowReach(Vec3{.33f,.10f,.07f})&&ShoulderZone::StowReach(Vec3{.33f,.10f,.07f},true));
    assert(!ShoulderZone::StowReach(Vec3{.32f,.07f,-.07f},true));
    ShoulderZone::EarContact ear;
    const float still[]{.19f,1.59f,.16f},reached[]{.20f,1.63f,.19f};
    assert(!ear.Update(still,100,false)&&!ear.Update(still,130,true));
    assert(ear.Update(reached,160,true,Right)&&ear.Update(reached,410,true,Left)&&ear.slot==Right);
    assert(!ear.Update(reached,430,false)&&!ear.Update(reached,450,true));
    ShoulderZone::ReachCue cue;
    assert(cue.Update(Right,true,43)&&!cue.Update(Right,true,44));
    assert(!cue.Update(-1,false,0)&&!cue.Update(Right,true,44));
    assert(!cue.Update(-1,true,0)&&!cue.Update(Right,true,0));
    assert(!cue.Update(Right,false,44)&&cue.Update(Right,true,44));
    cue.Consume(Left);
    assert(!cue.Update(Left,true,45)&&!cue.Update(Left,true,46));
    assert(!cue.Update(-1,true,0)&&cue.Update(Left,true,46));
    ShoulderZone::BladeStow blade;
    assert(!blade.Update(43,true,reached,500));
    assert(!blade.Update(43,true,reached,570));
    assert(blade.Update(43,true,reached,640));
    const float swing[]{.20f,1.63f,.173f};
    assert(!blade.Update(43,true,swing,652)); // Release during the forward swing, still inside the pocket.
    assert(!blade.Update(43,false,swing,660)&&!blade.Update(43,true,swing,690));
    ShoulderZone::ReachHeading heading;
    const Vec3 frontHands[]{{-.25f,-.2f,-.3f},{.25f,-.2f,-.3f}};
    const Vec3 reaching[]{{-.32f,.10f,.18f},{.32f,.10f,.18f}};
    const bool tracked[]{true,true};
    heading.Update(0,frontHands,tracked);
    heading.Update(1.f,reaching,tracked);
    assert(heading.yaw==0&&ShoulderZone::StowReach(reaching[0])==ShoulderZone::StowReach(reaching[1]));
    heading.Update(1.f,frontHands,tracked);
    assert(heading.yaw==1.f);
    Fixture f(false);f.Pick(Left,42);
    f.input.behindHead[Left]=true;f.input.handValid[Left]=false;
    f.input.freshGrip[Left]=true;
    assert(!f.Grip(Left,true).valid);
    const auto hiddenRelease=f.Grip(Left,false);
    assert(hiddenRelease.kind==CommandKind::Stow&&hiddenRelease.animateStow);
    Fixture invalid(false);invalid.Pick(Left,43);
    invalid.input.behindHead[Left]=true;invalid.input.handValid[Left]=false;
    assert(!invalid.Grip(Left,false).valid); // Missing input must not manufacture a release.
}
void ExistingWeaponsNeedDeliberateGrip(){
    Fixture f;f.native.hand[Right]=Small(10,f.input.hand[Right].position);
    f.input.gripDown[Right]=true;auto o=f.Tick();
    assert(o.hand[Right].state==State::Held&&o.hand[Right].controlled&&!o.command.valid);
    const auto drop=f.Grip(Right,false);assert(drop.kind==CommandKind::Drop&&drop.ref==10);
    f.Commit(drop);o=f.Tick();assert(o.hand[Right].state==State::Empty&&f.native.hand[Right].ref==0);
    for(bool held:{false,true}){
        Fixture quick(false);
        quick.Tick();
        quick.input.claimEquipped[Right]=true;
        quick.native.hand[Right]=Small(52,quick.input.hand[Right].position);
        const auto first=quick.Grip(Right,held);
        if(held){
            assert(!first.valid&&quick.output.hand[Right].controlled);
            assert(quick.Grip(Right,false).kind==CommandKind::Drop);
        }else assert(first.kind==CommandKind::Drop&&first.ref==52);
    }
}
void PickupPreviewMatchesCommand(){
    Fixture f;f.Add(90,Right);f.Add(12,Right);f.Tick();
    assert(f.engine.Preview(Right,f.native,f.input)==12); // Stable tie uses exact pickup selector.
    const auto pickup=f.Grip(Right,true);assert(pickup.ref==12);
    assert(f.engine.Preview(Right,f.native,f.input)==0); // Pending/owned item cannot remain highlighted.
    Fixture stale;stale.Add(50,Left);stale.Tick();stale.input.focused=false;
    assert(!stale.engine.Preview(Left,stale.native,stale.input));stale.input.focused=true;
    stale.input.handValid[Left]=false;assert(!stale.engine.Preview(Left,stale.native,stale.input));
    stale.input.handValid[Left]=true;stale.native.busy=true;assert(!stale.engine.Preview(Left,stale.native,stale.input));
}
void PickupHoldDropAndStow(){
    Fixture f;f.Pick(Left,11);
    for(int i=0;i<8;++i)assert(!f.Tick().command.valid);
    f.Chest(Left);auto o=f.Tick();assert(o.hand[Left].stowReady&&!o.command.valid);
    const auto stow=f.Grip(Left,false);assert(stow.kind==CommandKind::Stow);
    // No ghost disappearance while the native adapter has not accepted stow.
    assert(f.output.hand[Left].state==State::Held&&f.output.pending);
    f.Commit(stow);o=f.Tick();assert(o.hand[Left].state==State::Empty);
    f.input.hand[Right].position={0.6f,0,0};f.Pick(Right,12);
    const auto drop=f.Grip(Right,false);assert(drop.kind==CommandKind::Drop);
    f.Commit(drop);o=f.Tick();assert(o.hand[Right].state==State::Empty);
}
void NativeDenialNeverCreatesOwnership(){
    Fixture f;f.Add(20,Left);f.Tick();const auto pickup=f.Grip(Left,true);
    assert(pickup.valid&&f.output.hand[Left].state==State::Empty&&f.output.pending);
    for(int i=0;i<5;++i)assert(!f.Tick().command.valid);
    f.Commit(pickup,false);
    assert(!f.engine.Acknowledge(pickup.id,true));
    for(int i=0;i<5;++i){const auto o=f.Tick();assert(!o.command.valid&&o.hand[Left].state==State::Empty&&!o.hand[Left].armed);}
    assert(!f.Grip(Left,false).valid);
    const auto retry=f.Grip(Left,true);assert(retry.valid&&retry.id>pickup.id);f.Commit(retry);
    f.Tick();const auto drop=f.Grip(Left,false);f.Commit(drop,false);
    auto o=f.Tick();assert(o.hand[Left].state==State::Held&&!o.command.valid);
    f.Grip(Left,true);const auto retryDrop=f.Grip(Left,false);
    assert(retryDrop.kind==CommandKind::Drop);f.Commit(retryDrop);
}
void AcknowledgementAndCachedNativeSnapshots(){
    Fixture f;f.Add(21,Right);f.Tick();const auto pickup=f.Grip(Right,true);
    assert(!f.engine.Acknowledge(pickup.id+1,true));
    // Releasing before pickup completion is remembered without creating a
    // second native owner or replaying pickup.
    assert(!f.Grip(Right,false).valid);
    assert(f.engine.Acknowledge(pickup.id,true));
    for(int i=0;i<3;++i){const auto o=f.Tick();assert(o.pending&&!o.command.valid&&o.hand[Right].ref==21);}
    f.Apply(pickup);const auto drop=f.Tick().command;
    assert(drop.kind==CommandKind::Drop&&drop.expectedHandRef[Right]==21);f.Commit(drop);
    assert(!f.Tick().pending&&!f.engine.Acknowledge(pickup.id,true));

    // Native ownership can become visible before its asynchronous completion
    // callback. Its grip release must still be acted on after the callback.
    Fixture observed;observed.Add(22,Left);observed.Tick();
    const auto observedPickup=observed.Grip(Left,true);observed.Apply(observedPickup);
    auto o=observed.Tick();assert(o.hand[Left].ref==22&&o.pending&&!o.command.valid);
    assert(!observed.Grip(Left,false).valid);
    assert(observed.engine.Acknowledge(observedPickup.id,true));
    const auto observedDrop=observed.Tick().command;
    assert(observedDrop.kind==CommandKind::Drop);observed.Commit(observedDrop);
    Fixture cancelled;cancelled.Add(23,Right);cancelled.Tick();
    const auto accepted=cancelled.Grip(Right,true);assert(cancelled.engine.Acknowledge(accepted.id,true));
    cancelled.input.gripDown[Right]=false;cancelled.native.candidateCount=0;
    for(int i=0;i<35;++i)cancelled.Tick();
    assert(!cancelled.output.pending&&!cancelled.output.paused&&cancelled.output.hand[Right].state==State::Empty);
    Fixture nativeBusy;nativeBusy.Add(24,Right);nativeBusy.Tick();
    const auto busyAccepted=nativeBusy.Grip(Right,true);assert(nativeBusy.engine.Acknowledge(busyAccepted.id,true));
    nativeBusy.native.busy=true;nativeBusy.native.candidateCount=0;nativeBusy.input.gripDown[Right]=false;
    for(int i=0;i<35;++i)assert(!nativeBusy.Tick().command.valid);
    nativeBusy.native.busy=false;nativeBusy.Tick();
    assert(!nativeBusy.output.pending&&!nativeBusy.output.paused&&nativeBusy.output.hand[Right].state==State::Empty);
}
void BothHandsSerializeAndContend(){
    Fixture f;f.Add(30,Left);f.Add(31,Right);f.Tick();
    f.input.gripDown[0]=f.input.gripDown[1]=true;
    const auto first=f.Tick().command;assert(first.valid);f.Commit(first);
    const auto second=f.Tick().command;
    assert(second.valid&&second.hand!=first.hand&&second.ref!=first.ref&&second.expectedHandRef[first.hand]==first.ref);
    f.Commit(second);auto o=f.Tick();assert(o.hand[0].ref==30&&o.hand[1].ref==31);
    f.input.gripDown[0]=f.input.gripDown[1]=false;
    const auto drop1=f.Tick().command;assert(drop1.kind==CommandKind::Drop);f.Commit(drop1);
    const auto drop2=f.Tick().command;assert(drop2.kind==CommandKind::Drop&&drop2.hand!=drop1.hand);f.Commit(drop2);
    o=f.Tick();assert(o.hand[0].state==State::Empty&&o.hand[1].state==State::Empty);

    Fixture contested;contested.input.hand[0].position=contested.input.hand[1].position={0,0,0};
    contested.Add(32,Left);contested.Add(32,Right);contested.Tick();
    contested.input.gripDown[0]=contested.input.gripDown[1]=true;
    const auto winner=contested.Tick().command;assert(winner.valid);contested.Commit(winner);
    o=contested.Tick();assert(!o.command.valid);
    assert(o.hand[winner.hand].ref==32&&o.hand[1-winner.hand].state==State::Receive);
    for(int i=0;i<8;++i)assert(!contested.Tick().command.valid);
}
void SplitPickupAcknowledgesActualRef(){
    Fixture f;f.Add(300,Right);f.Tick();const auto pickup=f.Grip(Right,true);
    assert(!f.Grip(Right,false).valid);
    assert(f.engine.Acknowledge(pickup.id,true,301));
    for(int i=0;i<3;++i){const auto o=f.Tick();assert(o.pending&&!o.command.valid&&o.hand[Right].ref==301);}
    f.native.hand[Right]=Small(301,f.input.hand[Right].position);f.native.candidateCount=0;
    const auto drop=f.Tick().command;
    assert(drop.kind==CommandKind::Drop&&drop.ref==301&&drop.expectedHandRef[Right]==301);
    assert(!f.engine.Acknowledge(drop.id,true,302));
    f.Commit(drop);assert(!f.Tick().pending);

    Fixture conflict;conflict.native.hand[Left]=Small(400,conflict.input.hand[Left].position);
    conflict.input.gripDown[Left]=true;conflict.Add(401,Right);conflict.Tick();
    const auto second=conflict.Grip(Right,true);
    assert(second.valid&&!conflict.engine.Acknowledge(second.id,true,400));
    assert(conflict.engine.Acknowledge(second.id,true,402));
}
void TwoHandedSupportCannotDropPrimary(){
    Fixture f;auto& rifle=f.Add(40,Right);rifle.twoHanded=true;rifle.stowable=false;
    rifle.pickableHandsMask=1u<<Right;
    f.input.hand[Left].position=rifle.position;f.Tick();
    assert(!f.Grip(Left,true).valid&&f.output.hand[Left].state==State::Empty);
    f.Grip(Left,false);const auto pickup=f.Grip(Right,true);
    assert(pickup.kind==CommandKind::Pickup&&pickup.hand==Right);f.Commit(pickup);f.Tick();
    assert(!f.Grip(Left,true).valid&&f.output.hand[Left].state==State::Support&&f.output.hand[Left].primaryHand==Right);
    assert(!f.Grip(Left,false).valid&&f.native.hand[Right].ref==40&&f.output.hand[Left].state==State::Empty);
    f.Grip(Left,true);assert(f.output.hand[Left].state==State::Support);
    const auto transfer=f.Grip(Right,false);assert(transfer.kind==CommandKind::Transfer&&transfer.hand==Left);
    f.Commit(transfer);auto o=f.Tick();assert(o.hand[Left].state==State::Held&&o.hand[Right].state==State::Empty);

    Fixture existing;existing.native.hand[Right]=Small(41,existing.input.hand[Right].position);
    existing.native.hand[Right].twoHanded=true;existing.native.hand[Right].stowable=false;
    existing.input.gripDown[Right]=true;
    existing.input.hand[Left].position=existing.native.hand[Right].position;existing.Tick();
    existing.input.gripDown[Left]=existing.input.gripDown[Right]=true;
    o=existing.Tick();assert(o.hand[Left].state==State::Support&&o.hand[Right].controlled&&!o.command.valid);
    existing.input.foregripAllowed[Left]=false;o=existing.Tick();
    assert(o.hand[Left].state==State::Empty&&o.hand[Right].state==State::Held&&!o.command.valid);
    existing.Grip(Left,false);existing.Grip(Left,true);
    assert(existing.output.hand[Left].state==State::Empty);
    existing.input.foregripAllowed[Left]=true;
    existing.Grip(Left,false);existing.Grip(Left,true);
    assert(existing.output.hand[Left].state==State::Support);
    existing.input.hand[Right].position=o.chestCenter;
    const auto large=existing.Grip(Right,false);assert(large.kind==CommandKind::Transfer);

    Fixture left;auto& leftRifle=left.Add(42,Left);leftRifle.twoHanded=true;leftRifle.stowable=false;
    left.input.hand[Right].position=leftRifle.position;left.Tick();
    const auto leftPickup=left.Grip(Left,true);
    assert(leftPickup.kind==CommandKind::Pickup&&leftPickup.hand==Left);
    left.Commit(leftPickup);left.Tick();
    assert(!left.Grip(Right,true).valid&&left.output.hand[Right].state==State::Support&&
        left.output.hand[Right].primaryHand==Left&&left.native.hand[Right].ref==0);
    assert(!left.Grip(Right,false).valid&&left.output.hand[Right].state==State::Empty&&left.native.hand[Left].ref==42);
    left.Grip(Right,true);assert(left.output.hand[Right].state==State::Support);
    const auto leftDrop=left.Grip(Left,false);
    assert(leftDrop.kind==CommandKind::Transfer&&leftDrop.hand==Right&&leftDrop.expectedHandRef[Left]==42);
    left.Commit(leftDrop);o=left.Tick();
    assert(o.hand[Left].state==State::Empty&&o.hand[Right].state==State::Held);

    // A free slot may hold another item alongside a rifle. Reload arbitration
    // drops an independent left item before the native two-arm animation.
    Fixture occupied;occupied.Pick(Right,43);occupied.Add(44,Left).twoHanded=true;
    const auto extra=occupied.Grip(Left,true);assert(extra.valid&&extra.kind==CommandKind::Pickup);
    occupied.Commit(extra);occupied.Tick();assert(occupied.native.hand[0].ref==44&&occupied.native.hand[1].ref==43);
    // Releasing support during an authored animation must survive the pause.
    Fixture busy;busy.Pick(Right,45);busy.input.hand[Left].position=busy.input.hand[Right].position;
    busy.native.hand[Right].twoHanded=true;busy.Tick();busy.Grip(Left,true);
    assert(busy.output.hand[Left].state==State::Support);
    busy.native.busy=true;busy.Grip(Left,false);busy.native.busy=false;busy.Tick();
    assert(busy.output.hand[Left].state==State::Empty&&busy.output.hand[Right].state==State::Held);
}
void ForegripContactBeatsRemotePickup() {
    for(int primary:{Left,Right})for(float separation:{.05f,.16f})for(bool aimingDown:{true,false}) {
        Fixture f;
        const int support=1-primary;
        auto& rifle=f.native.hand[primary];
        rifle=Small(210+primary,{0,.90f,0});
        rifle.twoHanded=rifle.extended=rifle.gripSockets=true;
        rifle.grabEnd={0,.90f,.30f};
        rifle.gripRadius=.07f;
        rifle.otherGripRadius=.22f;
        f.input.gripDown[primary]=true;
        f.input.hand[primary].position=rifle.position;
        f.input.hand[support].position={separation,.90f,.30f};
        f.input.aim[support]=aimingDown?Vec3{0,-1,0}:Vec3{0,0,1};
        f.input.aimValid[support]=true;
        auto& floor=f.Add(220+primary,support);
        floor.position.y=0;
        floor.pickupRadius=InteractionFocus::FloorPickupReachMeters;
        f.Tick();
        if(separation<.12f||!aimingDown) {
            assert(!f.engine.Preview(support,f.native,f.input));
            assert(!f.Grip(support,true).valid);
            assert(f.output.hand[support].state==State::Support&&f.output.hand[support].ref==rifle.ref);
        }else {
            // The broader foregrip assist should not mask an intentionally
            // aimed floor pickup outside the direct-contact band.
            assert(f.engine.Preview(support,f.native,f.input)==floor.ref);
            const auto take=f.Grip(support,true);
            assert(take.kind==CommandKind::Pickup&&take.ref==floor.ref);
        }
    }
    Fixture pistol;
    pistol.Pick(Left,240);
    auto& floor=pistol.Add(241,Right);
    floor.pickupRadius=InteractionFocus::FloorPickupReachMeters;
    pistol.input.hand[Right].position={0,1.8f,0};
    pistol.input.aim[Right]={0,-1,0};
    pistol.input.aimValid[Right]=true;
    floor.position={0,0,0};
    pistol.Tick();
    assert(!pistol.engine.Preview(Right,pistol.native,pistol.input));
    assert(!pistol.Grip(Right,true).valid);
    pistol.Grip(Right,false);
    pistol.input.hand[Right].position.y=1.7f;
    pistol.Tick();
    assert(pistol.engine.Preview(Right,pistol.native,pistol.input)==floor.ref);
    const auto take=pistol.Grip(Right,true);
    assert(take.kind==CommandKind::Pickup&&take.ref==floor.ref);
}
void TrackingMenuFocusAndCalibrationPause(){
    for(int cause=0;cause<7;++cause){
        Fixture f;f.Pick(Left,50+cause);
        switch(cause){
            case 0:f.input.trackingValid=false;break;
            case 1:f.input.focused=false;break;
            case 2:f.native.gameplay=false;break;
            case 3:f.native.valid=false;break;
            case 4:f.input.poseAgeMs=101;break;
            case 5:f.input.handValid[Left]=false;break;
            case 6:f.input.calibrationGeneration=9;break;
        }
        f.input.gripDown[Left]=false;auto o=f.Tick();
        assert(!o.command.valid&&o.hand[Left].state==State::Held);
        f.input.trackingValid=f.input.focused=f.native.gameplay=f.native.valid=f.input.handValid[Left]=true;
        f.input.poseAgeMs=0;f.input.gripDown[Left]=true;o=f.Tick();
        assert(!o.command.valid&&o.hand[Left].state==State::Held&&o.hand[Left].armed);
        // The fresh tracked hold restores ownership; its release must drop.
        const auto drop=f.Grip(Left,false);assert(drop.kind==CommandKind::Drop);f.Commit(drop);
    }
    Fixture busy;busy.Add(60,Right);busy.native.busy=true;busy.Tick();
    assert(!busy.Grip(Right,true).valid);busy.native.busy=false;
    assert(!busy.Tick().command.valid);busy.Grip(Right,false);
    assert(busy.Grip(Right,true).kind==CommandKind::Pickup);
}
void ReleaseFollowsFreshGripLevel(){
    for(int h=0;h<2;++h){
        Config config;config.requireEquippedGrip=true;Engine engine(config);Snapshot snapshot{};Input input{};
        snapshot.valid=snapshot.gameplay=true;snapshot.generation=1;snapshot.playerId=47;
        input.focused=input.trackingValid=true;input.calibrationGeneration=1;input.handValid[0]=input.handValid[1]=true;
        for(unsigned frame=1;frame<4;++frame){input.frameId=frame;input.sampleTimeMs=frame*16;engine.Tick(snapshot,input);}
        snapshot.hand[h]=Small(778,{});input.frameId=4;input.sampleTimeMs=64;
        const auto drop=engine.Tick(snapshot,input).command;
        assert(drop.valid&&drop.kind==CommandKind::Drop&&drop.hand==h&&drop.ref==778);
    }
    for(int cause=0;cause<5;++cause){
        Fixture f;f.Pick(Right,1000+cause);
        if(cause==0)f.native.busy=true;
        if(cause==1)f.native.gameplay=false;
        if(cause==2)f.input.focused=false;
        if(cause==3)f.input.trackingValid=false;
        if(cause==4)f.input.handValid[Right]=false;
        f.input.gripDown[Right]=false;assert(!f.Tick().command.valid);
        f.native.busy=false;f.native.gameplay=f.input.focused=f.input.trackingValid=f.input.handValid[Right]=true;
        const auto drop=f.Tick().command;
        assert(drop.valid&&drop.kind==CommandKind::Drop&&drop.ref==std::uint32_t(1000+cause));
        f.Commit(drop);assert(f.Tick().hand[Right].state==State::Empty);
    }
    Fixture equipped;equipped.Tick();equipped.native.hand[Right]=Small(1100,{});
    for(int i=0;i<30;++i){const auto held=equipped.Tick();
        assert(!held.command.valid&&held.hand[Right].state==State::Held&&!held.hand[Right].controlled);}
    assert(!equipped.Grip(Right,true).valid&&equipped.output.hand[Right].controlled);
    const auto drop=equipped.Grip(Right,false);assert(drop.kind==CommandKind::Drop&&drop.ref==1100);
    equipped.Commit(drop);equipped.Tick();
    Fixture delayed;delayed.Add(1101,Right);delayed.Tick();const auto pickup=delayed.Grip(Right,true);
    delayed.Grip(Right,false);delayed.input.gripDown[Right]=true;delayed.Commit(pickup);
    assert(!delayed.Tick().command.valid&&delayed.native.hand[Right].ref==1101);
    assert(delayed.Grip(Right,false).kind==CommandKind::Drop);
}
void LifecycleAndUnexpectedNativeChanges(){
    Fixture f;f.Add(70,Left);f.Tick();const auto stale=f.Grip(Left,true);
    ++f.native.generation;f.native.playerId=99;auto o=f.Tick();
    assert(o.hand[Left].state==State::Empty&&!o.command.valid&&!f.engine.Acknowledge(stale.id,true));
    f.Grip(Left,false);const auto newer=f.Grip(Left,true);assert(newer.id>stale.id);f.Commit(newer);f.Tick();
    f.native.hand[Left]=Small(71,f.input.hand[Left].position);o=f.Tick();
    assert(o.hand[Left].ref==71&&o.hand[Left].controlled&&!o.command.valid);
    const auto drop=f.Grip(Left,false);assert(drop.ref==71);f.Commit(drop);f.Tick();
    f.native.hand[Left]=Small(72,{});f.native.hand[Right]=f.native.hand[Left];o=f.Tick();
    assert(o.paused&&!o.command.valid); // Invalid duplicate native attachment is never detached speculatively.
    f.native.hand[Left]={};f.native.hand[Right]={};o=f.Tick();assert(o.hand[Left].state==State::Empty);
}
void NearestCandidateMasksBoundsAndGeometry(){
    Fixture f;auto& first=f.Add(80,Right);first.position.x+=0.15f;
    auto& nearest=f.Add(81,Right);nearest.position.x+=0.03f;
    auto& notPickable=f.Add(82,Right);notPickable.pickable=false;
    auto& invalid=f.Add(83,Right);invalid.position.x=std::numeric_limits<float>::quiet_NaN();
    f.Tick();const auto pickup=f.Grip(Right,true);assert(pickup.ref==81);f.Commit(pickup);
    Fixture mask;mask.input.hand[0].position=mask.input.hand[1].position={0,0,0};
    mask.Add(84,Left).pickableHandsMask=1u<<Right;mask.Tick();
    assert(!mask.Grip(Left,true).valid);assert(mask.Grip(Right,true).ref==84);
    Fixture bounded;bounded.Add(85,Left);bounded.native.candidateCount=MaxCandidates+900;
    bounded.Tick();assert(bounded.Grip(Left,true).ref==85);
    Fixture invalidPose;invalidPose.Add(86,Left);invalidPose.Tick();
    invalidPose.input.hand[Left].position.x=std::numeric_limits<float>::infinity();
    assert(!invalidPose.Grip(Left,true).valid&&!invalidPose.output.hand[Left].armed);
    Fixture blocked;blocked.Add(87,Right);blocked.input.grabAllowed[Right]=false;blocked.Tick();
    assert(!blocked.Grip(Right,true).valid);blocked.Grip(Right,false);blocked.input.grabAllowed[Right]=true;
    const auto allowed=blocked.Grip(Right,true);assert(allowed.valid);blocked.Commit(allowed);blocked.Tick();
    blocked.input.grabAllowed[Right]=false;assert(blocked.Grip(Right,false).kind==CommandKind::Drop);
}
void StorageFrameAndHysteresis(){
    Fixture f;f.Pick(Left,90);
    f.input.chest.position={2,3,4};f.input.chest.forward={1,0,0};f.input.chest.up={0,1,0};
    const auto center=f.Tick().chestCenter;
    assert(std::fabs(center.x-2.08f)<0.0001f&&std::fabs(center.y-2.75f)<0.0001f&&std::fabs(center.z-4)<0.0001f);
    f.input.hand[Left].position=center;assert(!f.Tick().hand[Left].stowReady);
    for(int i=0;i<20;++i)f.Tick();assert(f.output.hand[Left].stowReady);
    for(int i=0;i<100;++i){f.input.hand[Left].position.x+=.0023f;assert(f.Tick().hand[Left].stowReady);}
    f.input.hand[Left].position.x+=0.04f;assert(!f.Tick().hand[Left].stowReady);
    assert(f.Grip(Left,false).kind==CommandKind::Drop);
    Fixture releaseAtChest;releaseAtChest.Pick(Right,92);
    releaseAtChest.input.hand[Right].position=releaseAtChest.Tick().chestCenter;
    assert(releaseAtChest.Grip(Right,false).kind==CommandKind::Drop);
    Fixture quick;quick.Pick(Right,93);quick.input.hand[Right].position=quick.Tick().chestCenter;
    quick.Tick();assert(quick.Grip(Right,false).kind==CommandKind::Drop);
    Fixture throwing;throwing.Pick(Right,94);throwing.Chest(Right);
    assert(throwing.output.hand[Right].stowReady);
    throwing.input.hand[Right].position.x+=.03f;
    assert(throwing.Grip(Right,false).kind==CommandKind::Drop);
    Fixture badChest;badChest.Pick(Right,91);badChest.input.chest.up={0,0,1};
    assert(badChest.Grip(Right,false).kind==CommandKind::Drop);
}
void DuplicateFramesAndDeferredCandidates(){
    Fixture f;f.Add(100,Left);f.Add(101,Right);f.Tick();
    f.input.gripDown[0]=f.input.gripDown[1]=true;const auto first=f.Tick().command;
    auto repeated=f.engine.Tick(f.native,f.input);assert(!repeated.command.valid&&repeated.pending);
    f.Commit(first);
    // The other queued press cannot pick a ref that has moved out of reach.
    for(std::size_t i=0;i<f.native.candidateCount;++i)if(f.native.candidates[i].ref!=first.ref)
        f.native.candidates[i].position={100,100,100};
    auto o=f.Tick();assert(!o.command.valid&&o.hand[1-first.hand].state==State::Empty);
    f.input.gripDown[first.hand]=false;const auto drop=f.Tick().command;f.Commit(drop,false);
    assert(!f.engine.Acknowledge(drop.id,true));
    repeated=f.engine.Tick(f.native,f.input);assert(!repeated.command.valid&&repeated.hand[first.hand].state==State::Held);
}
}
void TransientReleaseRetriesAreBounded(){
    Fixture f;f.Pick(Right,9701);f.Tick();
    auto drop=f.Grip(Right,false);assert(drop.valid);f.Commit(drop,false);
    for(int attempt=0;attempt<2;++attempt){
        for(int i=0;i<5;++i)assert(!f.Tick().command.valid);
        drop=f.Tick().command;assert(drop.valid&&drop.kind==CommandKind::Drop);f.Commit(drop,false);
    }
    for(int i=0;i<30;++i)assert(!f.Tick().command.valid);
    f.Grip(Right,true);drop=f.Grip(Right,false);assert(drop.valid);f.Commit(drop);f.Tick();
    assert(!f.native.hand[Right].ref);
}
void LongGunGripSocketsRejectReceiverAndTop(){
    Fixture f;auto& gun=f.Add(9702,Right);
    gun.position={0,0,0};gun.grabEnd={0,0,.5f};gun.extended=gun.twoHanded=gun.gripSockets=true;
    f.input.hand[Right].position={0,0,.25f};f.Tick();
    assert(!f.Grip(Right,true).valid); // Receiver between the two sockets.
    f.Grip(Right,false);f.input.hand[Right].position={0,.18f,.5f};
    assert(!f.Grip(Right,true).valid); // Above the fore-end, despite broad floor reach.
    f.Grip(Right,false);f.input.hand[Right].position=gun.position;
    const auto grab=f.Grip(Right,true);assert(grab.valid);f.Commit(grab);f.Tick();
    f.input.hand[Left].position={0,0,.25f};f.Grip(Left,true);
    assert(f.output.hand[Left].state==State::Empty);
    f.Grip(Left,false);f.input.hand[Left].position={0,.18f,.5f};f.Grip(Left,true);
    assert(f.output.hand[Left].state==State::Empty);
    f.Grip(Left,false);f.input.hand[Left].position={0,0,.5f};f.Grip(Left,true);
    assert(f.output.hand[Left].state==State::Support);
    f.Grip(Left,false);f.input.hand[Left].position={0,0,0};f.Grip(Left,true);
    assert(f.output.hand[Left].state==State::Receive); // Same handle is a handoff, not a fore-end grip.
}
void NativePickupWaitsForGripAndFloorRifleRemainsReachable(){
    for(int h:{Left,Right}){
        Fixture f;f.Tick();
        f.native.hand[h]=Small(9800+h,f.input.hand[h].position);
        f.native.hand[h].twoHanded=true;f.native.hand[h].stowable=false;
        f.native.busy=true;
        for(int frame=0;frame<20;++frame)assert(!f.Tick().command.valid);
        f.native.busy=false;
        for(int frame=0;frame<30;++frame){const auto held=f.Tick();
            assert(!held.paused&&!held.command.valid&&held.hand[h].state==State::Held&&!held.hand[h].controlled);}
        f.Grip(h,true);assert(f.output.hand[h].controlled);
        const auto drop=f.Grip(h,false);assert(drop.valid&&drop.kind==CommandKind::Drop);f.Commit(drop);f.Tick();
        assert(f.output.hand[h].state==State::Empty);
    }
    Fixture f;auto& gun=f.Add(9802,Right);gun.twoHanded=true;gun.extended=true;
    gun.position={.35f,0,-.6f};gun.grabEnd={.35f,0,.6f};
    f.input.hand[Right].position={.35f,.14f,0};f.Tick();
    const auto pickup=f.Grip(Right,true);
    assert(pickup.valid&&pickup.kind==CommandKind::Pickup&&pickup.ref==9802);
    f.Commit(pickup);f.Tick();
    const auto drop=f.Grip(Right,false);assert(drop.valid&&drop.kind==CommandKind::Drop);
    // VR pickup is already controlled: its first real release remains immediate.
}
void NativeActionsRetainControlledRelease(){
    for(int h:{Left,Right})for(unsigned scenario=0;scenario<6;++scenario){
        Fixture f(false);f.native.sceneGeneration=77;f.Pick(h,21000+h);
        const Item held=f.native.hand[h];
        for(unsigned frame=0;frame<4;++frame){
            f.native.busy=true;++f.native.generation;
            if(frame)f.native.hand[h]={}; // Authored animation borrows the native attachment.
            if(scenario!=1)f.input.gripDown[h]=false;
            assert(!f.Tick().command.valid);
        }
        f.native.busy=false;++f.native.generation;f.native.hand[h]=held;
        if(scenario==2)f.native.hand[h].ref+=100; // A different equipped object owns no old release.
        if(scenario==3)++f.native.sceneGeneration;
        if(scenario==4)f.input.trackingValid=false;
        if(scenario==5)f.input.focused=false;
        auto result=f.Tick();
        if(scenario==0){assert(result.command.valid&&result.command.kind==CommandKind::Drop&&result.command.ref==held.ref);
            assert(result.command.generation==f.native.generation);f.Commit(result.command);assert(!f.Tick().command.valid);}
        else {assert(!result.command.valid);
            if(scenario==4||scenario==5){f.input.trackingValid=f.input.focused=true;result=f.Tick();
                assert(result.command.valid&&result.command.kind==CommandKind::Drop&&result.command.ref==held.ref);}
            if(scenario==1){const auto drop=f.Grip(h,false);assert(drop.valid&&drop.ref==held.ref);}
        }
    }
    Fixture pending(false);pending.native.sceneGeneration=77;pending.Add(21200,Right);pending.Tick();
    const auto old=pending.Grip(Right,true);assert(old.valid);
    ++pending.native.generation;pending.Tick();assert(!pending.engine.Acknowledge(old.id,true));
}
void ReleasePocketsDistinguishStorageFromThrows(){
    for(int hand:{Left,Right})for(unsigned slot=0;slot<2;++slot){
        Config c;c.pockets.enabled=true;c.pockets.sidePouches=true;c.pockets.confirmation=false;
        Fixture f;f.engine=Engine(c);f.Pick(hand,30000+hand*10+slot);
        f.input.pocketFrameValid=true;f.input.pocketFrame.position={0,1.7f,0};
        f.input.hand[hand].position=PocketZones::Center(f.input.pocketFrame,c.pockets,slot);
        f.Tick();assert(!f.output.hand[hand].stowReady);
        for(unsigned i=0;i<10;++i)f.Tick();assert(f.output.hand[hand].stowReady);
        const auto steady=f.input.hand[hand].position;
        for(unsigned i=0;i<6;++i){
            f.input.sampleTimeMs-=16;f.input.hand[hand].position.x=steady.x+(i%2?.001f:-.001f);
            f.Tick();assert(f.output.hand[hand].stowReady); // Repeated millisecond tick, normal tracking jitter.
        }
        f.input.hand[hand].position=steady;
        // Walking, an elevator and body turning move the same pocket/hand;
        // they are not a physical throw relative to the character.
        for(unsigned i=0;i<10;++i){
            const float yaw=i*.12f;f.input.pocketFrame.forward={std::sin(yaw),0,std::cos(yaw)};
            f.input.pocketFrame.position={i*.05f,1.7f+i*.02f,-float(i)*.03f};
            f.input.hand[hand].position=PocketZones::Center(f.input.pocketFrame,c.pockets,slot);
            f.Tick();assert(f.output.hand[hand].stowReady);
        }
        const auto command=f.Grip(hand,false);assert(command.kind==CommandKind::Stow&&command.storagePocket==int(slot));
        // Native refusal must leave the real held item attached, never retry
        // the release as a Drop after a few frames.
        f.Commit(command,false);for(unsigned i=0;i<40;++i)assert(!f.Tick().command.valid);
        assert(f.native.hand[hand].ref==command.ref);
        f.Grip(hand,true);f.input.hand[hand].position={2,1,2};f.Tick();
        assert(f.Grip(hand,false).kind==CommandKind::Drop);

        Fixture throwing;throwing.engine=Engine(c);throwing.Pick(hand,31000+hand*10+slot);
        throwing.input.pocketFrameValid=true;throwing.input.pocketFrame.position={0,1.7f,0};
        throwing.input.hand[hand].position=PocketZones::Center(throwing.input.pocketFrame,c.pockets,slot);
        for(unsigned i=0;i<12;++i)throwing.Tick();assert(throwing.output.hand[hand].stowReady);
        // A fast flick cancels previously armed storage, even inside its zone.
        throwing.input.hand[hand].position.z+=.06f;
        assert(throwing.Grip(hand,false).kind==CommandKind::Drop);

        Fixture crossing;crossing.engine=Engine(c);crossing.Pick(hand,32000+hand*10+slot);
        crossing.input.pocketFrameValid=true;crossing.input.pocketFrame.position={0,1.7f,0};
        crossing.input.hand[hand].position=PocketZones::Center(crossing.input.pocketFrame,c.pockets,slot);
        assert(crossing.Grip(hand,false).kind==CommandKind::Drop); // No hidden catch on a fast pass.
    }
}

int main(){
    ReleasePocketsDistinguishStorageFromThrows();
    MenuPickupUsesPhysicalGrip();
    NativeActionsRetainControlledRelease();
    {
        const float basis[]{0,0,1,0,1,0,1,0,0},origin[]{0,1.6f,0},direction[]{.3f,-1.6f,0};
        const float position[]{0,0,0},center[]{0,0,0},half[]{.36f,.05f,.36f};float hit[3]{};
        assert(InteractionFocus::RayBox(origin,direction,basis,position,center,half,2,hit));
        assert(hit[0]>.28f&&hit[1]<=.051f); // Aim at an outfit's edge, not nearest point below the head.
        const float away[]{0,1,0};assert(!InteractionFocus::RayBox(origin,away,basis,position,center,half,2,hit));
        assert(!InteractionFocus::RayBox(origin,direction,basis,position,center,half,.5f,hit));
    }
    PickupPreviewMatchesCommand();
    TransientReleaseRetriesAreBounded();
    {
        Fixture f;auto& stored=f.Add(990,Right);stored.stored=true;stored.pickupRadius=.10f;
        stored.position=f.input.hand[Right].position;stored.position.x+=.20f;f.Tick();
        assert(!f.Grip(Right,true).valid); // The floor pickup radius must not draw a holstered gun.
        f.input.hand[Right].position=stored.position;assert(!f.Tick().command.valid);
        f.Grip(Right,false);auto draw=f.Grip(Right,true);assert(draw.ref==990);f.Commit(draw);f.Tick();
    }
    {
        Fixture f;f.Pick(Right,991);f.input.hand[Left].position=f.input.hand[Right].position;
        f.Grip(Left,true);assert(f.output.hand[Left].state==State::Receive);
        f.input.grabAllowed[Left]=false;f.Tick();assert(f.output.hand[Left].state==State::Empty);
        assert(f.output.hand[Right].state==State::Held); // Reload preempts only support, never the gun.
    }
    {
        Fixture f;auto& gun=f.Add(701,Right);gun.position={0,0,0};gun.grabEnd={0,0,1.2f};gun.extended=true;
        f.input.hand[Right].position={2,0,0};f.Tick();assert(!f.Grip(Right,true).valid);
        f.input.hand[Right].position={0,0,1.1f};const auto pickup=f.Tick().command;
        assert(pickup.kind==CommandKind::Pickup);f.Commit(pickup);f.Tick();
        f.input.hand[Left].position={0,0,1.05f};assert(!f.Grip(Left,true).valid);
        assert(f.output.hand[Left].state==State::Receive);
        const auto transfer=f.Grip(Right,false);assert(transfer.kind==CommandKind::Transfer&&transfer.hand==Left);
        f.Commit(transfer);f.Tick();assert(f.native.hand[Left].ref==701&&!f.native.hand[Right].ref);
        f.input.hand[Right].position={2,0,0};
        const auto drop=f.Grip(Left,false);assert(drop.kind==CommandKind::Drop);f.Commit(drop);
    }
    {
        Fixture f;f.Add(801,Left).consumable=true;f.Tick();
        const auto pickup=f.Grip(Left,true);assert(pickup.valid);
        assert(f.engine.Acknowledge(pickup.id,true));f.native.candidateCount=0;
        const auto collected=f.Tick();assert(!collected.pending&&collected.hand[Left].state==State::Empty);
        assert(!f.Grip(Left,false).valid); // Consumed ammo never creates a drop command.
    }
    LongGunGripSocketsRejectReceiverAndTop();
    NativePickupWaitsForGripAndFloorRifleRemainsReachable();
    ChestStorageDisabledByDefault();ExistingWeaponsNeedDeliberateGrip();PickupHoldDropAndStow();NativeDenialNeverCreatesOwnership();
    AcknowledgementAndCachedNativeSnapshots();SplitPickupAcknowledgesActualRef();BothHandsSerializeAndContend();TwoHandedSupportCannotDropPrimary();
    ForegripContactBeatsRemotePickup();
    TrackingMenuFocusAndCalibrationPause();ReleaseFollowsFreshGripLevel();LifecycleAndUnexpectedNativeChanges();NearestCandidateMasksBoundsAndGeometry();
    StorageFrameAndHysteresis();DuplicateFramesAndDeferredCandidates();
    for(unsigned side=0;side<2;++side){
        Fixture f;Config c;c.pockets.enabled=true;f.engine=Engine(c);
        f.Pick(Right,900+side);f.input.hand[Right].position=PocketZones::Center(f.input.chest,c.pockets,side);
        for(unsigned tick=0;tick<20;++tick)f.Tick();assert(f.output.hand[Right].stowReady);
        const auto stow=f.Grip(Right,false);assert(stow.kind==CommandKind::Stow&&stow.storagePocket==int(side));
        Fixture rifle;rifle.engine=Engine(c);rifle.Pick(Right,910+side);rifle.native.hand[Right].stowable=false;
        rifle.input.hand[Right].position=PocketZones::Center(rifle.input.chest,c.pockets,side);
        for(unsigned tick=0;tick<20;++tick)rifle.Tick();assert(!rifle.output.hand[Right].stowReady);
        assert(rifle.Grip(Right,false).kind==CommandKind::Drop);
    }
    for(unsigned side=0;side<2;++side){
        Config c;c.pockets.enabled=true;Fixture f;f.engine=Engine(c);f.Pick(Right,920+side);
        f.input.pocketFrameValid=true;f.input.pocketFrame.position={-110,1.7f,4};
        f.input.pocketHandValid[Right]=true;f.input.pocketHand[Right]={2,0,0};f.Tick();
        f.input.chest.position={-109.7f,1.25f,4.2f};f.input.chest.forward={1,0,0};
        f.input.pocketHand[Right]=PocketZones::Center(f.input.pocketFrame,c.pockets,side);
        for(unsigned tick=0;tick<20;++tick)f.Tick();assert(f.output.hand[Right].stowReady);
        auto stow=f.Grip(Right,false);assert(stow.kind==CommandKind::Stow&&stow.storagePocket==int(side));
        Fixture draw;draw.engine=Engine(c);draw.input.pocketFrameValid=true;draw.input.pocketFrame=f.input.pocketFrame;
        draw.input.hand[Right].position={2,0,0};draw.input.pocketHandValid[Right]=true;draw.input.pocketHand[Right]=f.input.pocketHand[Right];
        auto& item=draw.Add(930+side,Right);item.stored=true;item.position=draw.input.pocketHand[Right];item.pickupRadius=c.pockets.radius;
        draw.Tick();assert(draw.Grip(Right,true).kind==CommandKind::Pickup);
    }
    for(unsigned hand=0;hand<2;++hand){
        Config c;c.pockets.enabled=true;c.pockets.confirmation=true;
        Fixture f;f.engine=Engine(c);f.Pick(hand,950+hand);
        f.input.hand[hand].position=PocketZones::Center(f.input.chest,c.pockets,hand);
        for(unsigned i=0;i<6;++i)f.Tick();assert(f.output.hand[hand].stowReady); // Explicit button confirmation needs no hidden dwell timer.
        for(unsigned i=0;i<8;++i)f.Tick();assert(f.output.hand[hand].stowReady);
        assert(f.Grip(hand,false).kind==CommandKind::Drop); // Release never silently stores.
        Fixture confirmed;confirmed.engine=Engine(c);confirmed.Pick(hand,960+hand);
        confirmed.input.hand[hand].position=PocketZones::Center(confirmed.input.chest,c.pockets,hand);
        for(unsigned i=0;i<45;++i)confirmed.Tick();
        confirmed.input.storageConfirm=true;const auto command=confirmed.Tick().command;
        assert(command.valid&&command.kind==CommandKind::Stow&&command.hand==int(hand)&&confirmed.input.gripDown[hand]);
        confirmed.Commit(command);assert(!confirmed.Tick().command.valid);
        Fixture ownButton;ownButton.engine=Engine(c);ownButton.Pick(hand,970+hand);
        ownButton.input.hand[hand].position=PocketZones::Center(ownButton.input.chest,c.pockets,hand);
        for(unsigned i=0;i<25;++i)ownButton.Tick();
        ownButton.input.storageConfirm=true;ownButton.input.storageConfirmMask=1u<<(1-hand);
        assert(!ownButton.Tick().command.valid);
        ownButton.input.storageConfirmMask=1u<<hand;const auto exact=ownButton.Tick().command;
        assert(exact.valid&&exact.kind==CommandKind::Stow&&exact.hand==int(hand));
    }
    {
        Fixture f;Config c;c.pickupRadius=1.25f;f.engine=Engine(c);f.input.hand[Left].position={};
        auto& side=f.Add(12000,Left);side.position={.25f,0,.4f};
        auto& pointed=f.Add(12001,Left);pointed.position={0,0,.9f};
        f.input.aimValid[Left]=true;f.input.aim[Left]={0,0,1};f.Tick();
        assert(f.engine.Preview(Left,f.native,f.input)==12001);
        const auto cmd=f.Grip(Left,true);assert(cmd.valid&&cmd.ref==12001);
    }
    {
        Fixture f(false);auto& wire=f.Add(15000,Left);wire.twoHanded=true;wire.preferredPrimary=Right;
        f.Tick();auto pick=f.Grip(Left,true);f.Commit(pick);f.Tick();
        f.input.hand[Right]=f.input.hand[Left];
        const auto transfer=f.Grip(Right,true);assert(transfer.valid&&transfer.kind==CommandKind::Transfer&&transfer.hand==Right);
        assert(f.input.gripDown[Left]&&f.input.gripDown[Right]);f.Commit(transfer);f.Tick();
        assert(f.output.hand[Right].state==State::Held&&f.output.hand[Left].state==State::Support);
        assert(f.native.hand[Right].ref==15000&&!f.native.hand[Left].ref);
        // Releasing the support opens the wire, without dropping its other handle.
        assert(!f.Grip(Left,false).valid);assert(f.output.hand[Left].state==State::Empty&&f.native.hand[Right].ref==15000);
    }
    for(int hand:{Left,Right}){
        Fixture f(false);f.Add(17000,hand);
        auto& blade=f.Add(17001,hand);blade.embedded=true;blade.position.z+=.12f;
        f.Tick();assert(f.engine.Preview(hand,f.native,f.input)==17001);
        const auto pickup=f.Grip(hand,true);assert(pickup.valid&&pickup.ref==17001);
    }
    for(unsigned hand=0;hand<2;++hand){
        Config c;c.pockets.enabled=c.pockets.sharedPouch=c.pockets.confirmation=true;c.pockets.right=0;
        c.pockets.up=-.46f;c.pockets.forward=.38f;c.pockets.radius=.18f;
        Fixture f;f.engine=Engine(c);f.Pick(hand,16000+hand);
        const auto center=PocketZones::Center(f.input.chest,c.pockets,0);
        f.input.hand[hand].position={5,5,5}; // A divergent controller target cannot move the pouch contact.
        f.input.pocketHand[hand]=center;f.input.pocketHandValid[hand]=true;
        f.Tick();assert(f.output.hand[hand].stowReady); // No hidden angle, exit/re-enter or hover timer.
        f.input.pocketHand[hand].x+=.19f;f.Tick();assert(!f.output.hand[hand].stowReady); // Same exact radius as the hint, including after entry.
        f.input.pocketHand[hand]=center;f.Tick();assert(f.output.hand[hand].stowReady);
        f.input.storageConfirm=true;f.input.storageConfirmMask=1u<<hand;const auto stow=f.Tick().command;
        assert(stow.valid&&stow.kind==CommandKind::Stow&&stow.storagePocket==0&&stow.hand==int(hand));
        Fixture outside;outside.engine=Engine(c);outside.Pick(hand,16100+hand);
        outside.input.hand[hand].position=center;outside.input.pocketHand[hand]={5,5,5};outside.input.pocketHandValid[hand]=true;
        outside.Tick();assert(!outside.output.hand[hand].stowReady);
    }
    for(bool shared:{false,true})for(int hand:{Left,Right}){
        Config c;c.pockets.enabled=c.pockets.confirmation=true;c.pockets.sharedPouch=shared;c.pockets.right=0;c.pockets.radius=.14f;
        Fixture f;f.engine=Engine(c);const auto center=PocketZones::Center(f.input.chest,c.pockets,0);
        auto& item=f.Add(19000+hand,hand);item.position=center;item.stored=true;item.pickupRadius=.14f;
        f.input.pocketHandValid[hand]=true;f.input.pocketHand[hand]=center;f.Tick();
        assert(!f.Grip(hand,true).valid); // Grip alone is ammunition supply, never a hidden weapon draw.
        f.input.storageConfirmMask=1u<<hand;auto draw=f.Tick().command;
        assert(draw.valid&&draw.kind==CommandKind::Pickup&&draw.hand==hand&&draw.ref==19000u+hand);
        Fixture first;first.engine=Engine(c);auto& stored=first.Add(19100+hand,hand);stored.position=center;stored.stored=true;stored.pickupRadius=.14f;
        first.input.pocketHandValid[hand]=true;first.input.pocketHand[hand]=center;first.Tick();
        first.input.storageConfirmMask=1u<<hand;assert(!first.Tick().command.valid);
        assert(first.Grip(hand,true).kind==CommandKind::Pickup); // Holding A/X first is comfortable and supported.
        Fixture large;large.engine=Engine(c);large.Pick(hand,19200+hand);large.native.hand[hand].twoHanded=true;large.native.hand[hand].stowable=false;
        large.input.pocketHandValid[hand]=true;large.input.pocketHand[hand]=center;
        large.input.storageConfirmMask=1u<<hand;assert(!large.Tick().hand[hand].stowReady&&!large.output.command.valid);
    }
    for(unsigned side=0;side<2;++side)for(unsigned hand=0;hand<2;++hand){
        Config c;c.pockets.enabled=c.pockets.confirmation=c.pockets.sidePouches=true;
        c.pockets.right=.28f;c.pockets.up=-.62f;c.pockets.forward=.02f;c.pockets.radius=.18f;
        Fixture f;f.engine=Engine(c);f.input.pocketHandValid[hand]=true;
        f.input.pocketHand[hand]=PocketZones::Center(f.input.chest,c.pockets,side);
        for(unsigned slot=0;slot<2;++slot){auto& item=f.Add(20000+slot,hand);item.stored=true;
            item.position=PocketZones::Center(f.input.chest,c.pockets,slot);item.pickupRadius=c.pockets.radius;}
        f.Tick();assert(!f.Grip(hand,true).valid);f.input.storageConfirmMask=1u<<hand;
        const auto cmd=f.Tick().command;assert(cmd.valid&&cmd.ref==20000+side&&cmd.hand==int(hand));
    }
    // Raised and floor firearms route the same per-hand aim/contact result
    // into preview and the exact native pickup request.
    for(int h:{Left,Right}){
        Fixture raised;auto& rack=raised.Add(20900+h,h);
        rack.position=raised.input.hand[h].position;rack.position.z=.55f;
        rack.pickupRadius=InteractionFocus::WeaponPickupReachMeters;rack.weaponPickup=true;
        raised.input.aim[h]={0,0,1};raised.input.aimValid[h]=true;raised.Tick();
        assert(!raised.engine.Preview(h,raised.native,raised.input)&&!raised.Grip(h,true).valid);
        raised.Grip(h,false);
        const float origin[3]{},aim[3]{0,0,1},aimed[3]{0,0,.55f},adjacent[3]{.09f,0,.16f};
        const auto rackAim=InteractionFocus::WeaponRay(origin,aim,aimed,aimed,rack.pickupRadius);
        rack.weaponPickupScore[h]=InteractionFocus::WeaponScore(.55f,.55f,rackAim,.53f,rack.pickupRadius,true);
        auto& nearby=raised.Add(21000+h,h);nearby.weaponPickup=true;nearby.pickupRadius=rack.pickupRadius;
        const auto nearbyAim=InteractionFocus::WeaponRay(origin,aim,adjacent,adjacent,nearby.pickupRadius);
        nearby.weaponPickupScore[h]=InteractionFocus::WeaponScore(.184f,.184f,nearbyAim,-1,nearby.pickupRadius,true);
        assert(rack.weaponPickupScore[h]>=0&&nearby.weaponPickupScore[h]>rack.weaponPickupScore[h]);
        assert(InteractionFocus::WeaponScore(1.55f,1.55f,rackAim,-1,rack.pickupRadius,true)<0);
        assert(raised.engine.Preview(h,raised.native,raised.input)==rack.ref&&raised.Grip(h,true).ref==rack.ref);

        Fixture f;auto& gun=f.Add(20000+h,h);gun.position={0,-1.1f,.45f};gun.twoHanded=true;
        gun.pickupRadius=InteractionFocus::WeaponPickupReachMeters;
        const float down[3]{0,-1,0},receiver[3]{.04f,-1.31f,.50f},barrel[3]{.04f,-1.31f,-.18f};
        const auto gunAim=InteractionFocus::WeaponRay(origin,down,receiver,barrel,gun.pickupRadius);
        gun.weaponPickup=true;gun.weaponPickupScore[h]=InteractionFocus::WeaponScore(1.31f,1.40f,gunAim,-1,gun.pickupRadius,true);
        assert(gun.weaponPickupScore[h]>=0&&gunAim.side<.05f);
        assert(InteractionFocus::WeaponScore(0,.03f,{.03f,.02f},0,gun.pickupRadius,true)<
               InteractionFocus::WeaponScore(0,.20f,{.03f,.12f},0,gun.pickupRadius,true));
        gun.gripSockets=gun.extended=true;gun.grabEnd={0,-1.1f,.8f};gun.gripRadius=.06f;
        f.input.hand[h].position={0,0,0};f.input.aim[h]={0,-1,0};f.input.aimValid[h]=true;
        f.Tick();assert(f.engine.Preview(h,f.native,f.input)==gun.ref);
        const auto take=f.Grip(h,true);assert(take.kind==CommandKind::Pickup&&take.hand==h);f.Commit(take);
    }
    {
        const float origin[]{0.f,0.f,0.f},forward[]{0.f,0.f,1.f};
        const float basis[]{0.f,0.f,1.f,0.f,1.f,0.f,1.f,0.f,0.f};
        const float box[]{.03f,.03f,.06f};
        constexpr float reach=InteractionFocus::WeaponPickupReachMeters,radius=InteractionFocus::WeaponPickupRadiusMeters;
        const float nearEdge[]{.159f,0.f,.58f},corner[]{.15f,.15f,.58f},behind[]{.14f,0.f,-.08f};
        float hit[3]{};
        assert(!InteractionFocus::RayBox(origin,forward,basis,nearEdge,origin,box,reach,hit));
        const auto within=InteractionFocus::WeaponBox(origin,forward,basis,nearEdge,origin,box,reach,radius);
        const auto outside=InteractionFocus::WeaponBox(origin,forward,basis,corner,origin,box,reach,radius);
        const auto rear=InteractionFocus::WeaponBox(origin,forward,basis,behind,origin,box,reach,radius);
        assert(within.along>.49f&&InteractionFocus::WeaponScore(.55f,.60f,within,-1,reach,true)>=0);
        assert(outside.side>radius&&InteractionFocus::WeaponScore(.55f,.60f,outside,-1,reach,true)<0);
        assert(InteractionFocus::WeaponScore(.19f,.20f,rear,-1,reach,true)<0);
    }
    for(int h:{Left,Right}){
        using InteractionFocus::WeaponScore;
        constexpr float reach=InteractionFocus::WeaponPickupReachMeters;
        const float floor=InteractionFocus::WeaponAimRadius(1.2f,.96f);
        const float level=InteractionFocus::WeaponAimRadius(.1f,.96f);
        assert(InteractionFocus::WeaponAimRadius(1.2f,.15f)==level);
        const float almostLevel=InteractionFocus::WeaponAimRadius(.29f,.96f);
        assert(almostLevel>level&&almostLevel<floor);
        assert(WeaponScore(1.23f,1.24f,{1.2f,.20f},-1,reach,true,floor)>=0);
        assert(WeaponScore(1.23f,1.24f,{1.2f,.20f},-1,reach,true,level)<0);
        assert(WeaponScore(1.41f,1.42f,{1.39f,.08f},-1,reach,true,floor)<0);
        assert(WeaponScore(.52f,.55f,{.51f,.17f},.48f,reach,true,floor)<
               WeaponScore(.57f,.58f,{.56f,.01f},.53f,reach,true,floor));

        Fixture pile;pile.input.aim[h]={0,-1,0};pile.input.aimValid[h]=true;
        auto& closer=pile.Add(21100+h,h);closer.weaponPickup=true;
        closer.weaponPickupScore[h]=WeaponScore(.95f,.98f,{.93f,.20f},-1,reach,true,floor);
        auto& aligned=pile.Add(21200+h,h);aligned.weaponPickup=true;
        aligned.weaponPickupScore[h]=WeaponScore(1.22f,1.24f,{1.2f,.16f},-1,reach,true,floor);
        pile.Tick();assert(pile.engine.Preview(h,pile.native,pile.input)==aligned.ref);
        const auto take=pile.Grip(h,true);assert(take.valid&&take.ref==aligned.ref&&take.hand==h);
    }
    // Both hand orders: a fresh receiving grip in the release frame transfers
    // directly. A squeeze one frame later has a short contact-only grace.
    for(int h:{Left,Right})for(bool delayed:{false,true}){
        Fixture f;f.Pick(h,20100+h);const int receiver=1-h;
        f.input.hand[receiver].position=f.input.hand[h].position;f.input.gripDown[h]=false;
        f.input.gripDown[receiver]=!delayed;
        auto command=f.Tick().command;
        if(delayed){assert(!command.valid);command=f.Grip(receiver,true);}
        assert(command.kind==CommandKind::Transfer&&command.hand==receiver);f.Commit(command);f.Tick();
        assert(f.output.hand[receiver].state==State::Held&&!f.native.hand[h].ref);
    }
    {
        Fixture f;f.Pick(Right,20200);f.input.hand[Left].position=f.input.hand[Right].position;
        assert(!f.Grip(Right,false).valid);
        Command drop{};for(unsigned n=0;n<7&&!drop.valid;++n)drop=f.Tick().command;
        assert(drop.kind==CommandKind::Drop); // No receiving squeeze: the contact grace expires.
    }
    {
        Fixture f;f.Pick(Right,20201);f.input.hand[Left].position=f.input.hand[Right].position;
        f.input.grabAllowed[Left]=false;f.Grip(Left,true); // Grip belongs to a reload gesture.
        f.input.grabAllowed[Left]=true;
        const auto drop=f.Grip(Right,false);
        assert(drop.kind==CommandKind::Drop); // An old held grip cannot steal ownership.
    }
    ShoulderStow();
    std::puts("Interaction logic: grip ownership, both hands, drop/stow, support, native denial, asynchronous completion, lifecycle and tracking recovery: PASS");
}
