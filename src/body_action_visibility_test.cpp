#include "body_action_visibility.hpp"
#include "gameplay_camera_fixture.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <initializer_list>
int main(){
    assert(BodyActionVisibility::UseVRPolicy(true,false,true)); // Hostage visibility does not depend on the scripted-action camera option.
    assert(!BodyActionVisibility::UseVRPolicy(false,true,true));
    assert(!BodyActionVisibility::UseVRPolicy(true,false,false));
    assert(BodyActionVisibility::PhysicalGripView(true,true,true,true));
    assert(!BodyActionVisibility::PhysicalGripView(false,true,true,true)); // Desktop.
    assert(!BodyActionVisibility::PhysicalGripView(true,false,true,true)); // Mirror.
    assert(!BodyActionVisibility::PhysicalGripView(true,true,false,true)); // Cutscene/menu.
    assert(!BodyActionVisibility::PhysicalGripView(true,true,true,false)); // Release restores body.

    unsigned char exe[1]{},data[0x6980]{},player[0x1100]{},manager[8]{},action[0x18]{};
    GameplayCameraFixture f;f.Init(exe,data,player);
    const auto base=reinterpret_cast<std::uintptr_t>(exe),d=reinterpret_cast<std::uintptr_t>(data),p=reinterpret_cast<std::uintptr_t>(player);
    const auto read=[](std::uintptr_t address,auto& value){std::memcpy(&value,reinterpret_cast<void*>(address),sizeof(value));return true;};
    GameplayCameraFixture::Put(data,0xA40,p);
    GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
    GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000009));
    GameplayCameraFixture::Put(f.controller,0xB0,reinterpret_cast<std::uintptr_t>(f.strategy));
    f.Mode(7);player[0xFF5]=player[0x88]=1;
    int nativeCalls=0;bool nativeHidden=false;
    const auto query=[&](std::uintptr_t geometry,bool enabled=true){return BodyActionVisibility::Query(base,d,p,geometry,enabled,read,[&](){++nativeCalls;return nativeHidden;});};
    unsigned char saved[sizeof(player)];std::memcpy(saved,player,sizeof(player));
    assert(query(p)&&query(p)&&nativeCalls==0); // Both eyes, no persistent hide state.
    assert(std::memcmp(saved,player,sizeof(player))==0);
    unsigned char tie[0xB4]{},otherTie[0xB4]{};
    const auto t=reinterpret_cast<std::uintptr_t>(tie),other=reinterpret_cast<std::uintptr_t>(otherTie);
    int tieNativeCalls=0;
    const auto tieQuery=[&](std::uintptr_t geometry,bool enabled=true){return BodyActionVisibility::Query(base,d,p,geometry,enabled,read,[&](){++tieNativeCalls;return false;});};
    GameplayCameraFixture::Put(tie,0,base+0x3828CC);GameplayCameraFixture::Put(otherTie,0,base+0x3828CC);
    GameplayCameraFixture::Put(player,0xFD8,t);
    const auto disguiseTie=[&](std::uintptr_t geometry,bool fps=true,bool main=true){return BodyActionVisibility::DisguiseTie(base,p,geometry,fps,main,read);};
    GameplayCameraFixture::Put(player,0xFD0,p+16);GameplayCameraFixture::Put(player,0xFD4,p+16);
    assert(!disguiseTie(t)); // Original suit keeps its native tie.
    GameplayCameraFixture::Put(player,0xFD0,p+32);
    assert(disguiseTie(t)&&disguiseTie(t)); // Both eyes; no visibility writes.
    assert(!disguiseTie(other)&&!disguiseTie(p)); // No other actor or outfit mesh hidden.
    assert(!disguiseTie(t,false)&&!disguiseTie(t,true,false)); // Desktop/observer and mirror untouched.
    GameplayCameraFixture::Put(player,0xFD4,std::uintptr_t(0));assert(!disguiseTie(t));
    GameplayCameraFixture::Put(player,0xFD4,p+16);GameplayCameraFixture::Put(tie,0,std::uintptr_t(1));assert(!disguiseTie(t));
    GameplayCameraFixture::Put(tie,0,base+0x3828CC);
    assert(tieQuery(t)&&tieQuery(t)&&tieNativeCalls==0); // Only current player tie, both eyes.
    assert(!tieQuery(other)&&tieNativeCalls==1); // Another tie using the same native function stays visible.
    GameplayCameraFixture::Put(tie,0,std::uintptr_t(1));assert(!tieQuery(t)&&tieNativeCalls==2);
    GameplayCameraFixture::Put(tie,0,base+0x3828CC);
    assert(!tieQuery(t,false)&&tieNativeCalls==3);
    assert(!query(p+1)&&nativeCalls==1); // Corpse/NPC geometry is untouched.
    assert(!query(p,false)&&nativeCalls==2); // Desktop/menu/disabled VR use native result.
    GameplayCameraFixture::Put(action,4,std::uint32_t(0));
    assert(!tieQuery(t)&&tieNativeCalls==4); // Tie restored with the actor at completion.
    assert(!query(p)&&nativeCalls==3); // Completion immediately restores native rendering.
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000002));
    assert(!query(p)&&nativeCalls==4); // Clothes and other scripted actions excluded.
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000009));
    GameplayCameraFixture::Put(f.controller,0xB0,std::uintptr_t(1));
    assert(!query(p)&&nativeCalls==5); // Foreign camera strategy excluded.
    nativeHidden=true;assert(query(p)&&nativeCalls==6); // Preserve native hide decisions.
    // Native melee owns an authored full-body clip in ordinary/observation
    // player cameras. It must not remove the target, nor enable native IK.
    nativeHidden=false;f.Mode(2);player[0xFF5]=player[0x88]=1;
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000006));
    GameplayCameraFixture::Put(action,0x0C,p);
    for(const auto table:NativeMeleeAction::Tables){
        GameplayCameraFixture::Put(action,0,base+table);
        const int calls=nativeCalls,tieCalls=tieNativeCalls;
        assert(query(p)&&query(p)&&tieQuery(t)&&tieQuery(t));
        assert(nativeCalls==calls&&tieNativeCalls==tieCalls);
        assert(!query(p+1)&&!tieQuery(other)); // Victim and foreign tie preserved.
        assert(!GameplayCamera::ControlsAllowed(base,d,p,read)); // Render only.
    }
    unsigned char duringMelee[sizeof(player)];std::memcpy(duringMelee,player,sizeof(player));
    assert(query(p)&&std::memcmp(duringMelee,player,sizeof(player))==0);
    GameplayCameraFixture::Put(action,0x0C,p+1);assert(!query(p)&&!tieQuery(t));
    GameplayCameraFixture::Put(action,0x0C,p);
    GameplayCameraFixture::Put(action,0,base+0x392228);assert(!query(p)); // Generic PlayAnim is not an attack class.
    GameplayCameraFixture::Put(action,0,base+0x391964);
    GameplayCameraFixture::Put(f.controller,0xA8,reinterpret_cast<std::uintptr_t>(f.strategy));f.Mode(4);
    assert(query(p)&&tieQuery(t));
    GameplayCameraFixture::Put(f.controller,0xA8,std::uintptr_t(1));assert(!query(p));
    f.Mode(2);player[0xFF5]=player[0x88]=0;assert(query(p)); // Melee can keep ordinary first person.
    GameplayCameraFixture::Put(manager,4,std::uintptr_t(0));assert(!query(p)&&!tieQuery(t)); // Completion/cancellation restores body and tie.
    GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
    assert(!query(p,false)); // VR/render option off still uses native behavior.
    f.Mode(8);assert(!query(p)); // Cutscenes never become a melee VR view.
    for(const auto table:{NativeMeleeAction::GarroteTable,NativeMeleeAction::SyringeTable}){
        const unsigned ownerOffset=table==NativeMeleeAction::GarroteTable?8:12;
        const unsigned otherOffset=ownerOffset==8?12:8;
        GameplayCameraFixture::Put(action,0,base+table);
        GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000007));
        GameplayCameraFixture::Put(action,ownerOffset,p);
        GameplayCameraFixture::Put(action,otherOffset,p+1);
        f.Mode(2);player[0xFF5]=player[0x88]=1;
        assert(query(p)&&query(p)&&tieQuery(t)&&tieQuery(t)); // Both eyes, both injection modes share the class.
        assert(!query(p+1)&&!tieQuery(other)); // Target stays visible.
        assert(!GameplayCamera::ControlsAllowed(base,d,p,read)); // No native IK/control exception.
        f.Mode(4);GameplayCameraFixture::Put(f.controller,0xA8,reinterpret_cast<std::uintptr_t>(f.strategy));
        assert(query(p)&&tieQuery(t));
        GameplayCameraFixture::Put(action,ownerOffset,p+1);
        GameplayCameraFixture::Put(action,otherOffset,p);assert(!query(p)); // Being the victim cannot hide the player.
        GameplayCameraFixture::Put(action,ownerOffset,p);
        GameplayCameraFixture::Put(action,4,std::uint32_t(0));assert(!query(p)); // Class alone cannot qualify an uninitialized action.
        GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000007));
        GameplayCameraFixture::Put(manager,4,std::uintptr_t(0));assert(!query(p)&&!tieQuery(t)); // Finish/cancel restores immediately.
        GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
        assert(!query(p,false));f.Mode(8);assert(!query(p)); // Disabled VR and cutscenes retain native rendering.
    }
    GameplayCameraFixture::Put(action,0,base+0x3923E0);GameplayCameraFixture::Put(action,4,NativeHostageAction::Grab);
    GameplayCameraFixture::Put(action,0x10,p);GameplayCameraFixture::Put(action,8,p+1);
    f.Mode(2);player[0xFF5]=1;player[0x88]=1;
    const auto hostageQuery=[&](std::uintptr_t geometry,unsigned flags){return BodyActionVisibility::Query(base,d,p,geometry,true,read,[](){return false;},flags);};
    assert(!hostageQuery(p,1)&&!hostageQuery(p,0x80)&&!hostageQuery(p,0x81)); // All arm flags reach the part classifier.
    assert(hostageQuery(t,0x80)&&!hostageQuery(other,1)&&!hostageQuery(p+1,1));
    assert(BodyActionVisibility::Query(base,d,p,p,true,read,[](){return true;},0x80)); // Classified FPS torso/legs can still be suppressed.

    const auto failed=[](std::uintptr_t,auto&){return false;};
    assert(!BodyActionVisibility::Query(base,d,p,p,true,failed,[](){return false;}));
    // Death must not depend on the suit's retained FPS bit or an old action.
    unsigned char modifier[0x310]{},ragdoll[0x220]{};
    GameplayCameraFixture::Put(player,0x84,reinterpret_cast<std::uintptr_t>(modifier));
    GameplayCameraFixture::Put(modifier,0x308,reinterpret_cast<std::uintptr_t>(ragdoll));
    GameplayCameraFixture::Put(player,0xFA4,0.f);ragdoll[0x21B]=1;
    assert(BodyActionVisibility::Dead(base,d,p,read));
    player[0x104C]=1;assert(BodyActionVisibility::Dead(base,d,p,read));
    assert(!BodyActionVisibility::DeathPrimitive(1,true)&&!BodyActionVisibility::DeathPrimitive(0x81,true));
    assert(BodyActionVisibility::DeathPrimitive(0x80,true)&&BodyActionVisibility::DeathPrimitive(0,true));
    assert(!BodyActionVisibility::DeathPrimitive(0,false)); // Retain root until per-part classification.
    assert(BodyActionVisibility::InventoryArm(true,true,true,true,0x80));
    assert(!BodyActionVisibility::InventoryArm(true,true,true,false,0x80));
    assert(!BodyActionVisibility::InventoryArm(true,true,true,true,0x81));
    assert(!BodyActionVisibility::InventoryArm(true,false,true,true,0x80));
    assert(!BodyActionVisibility::InventoryArm(true,true,false,true,0x80));
    assert(!BodyActionVisibility::InventoryArm(false,true,true,true,0x80));
    GameplayCameraFixture::Put(modifier,0x308,std::uintptr_t(0));
    GameplayCameraFixture::Put(action,0,base+0x3932CC);GameplayCameraFixture::Put(action,4,0x1000003Eu);
    GameplayCameraFixture::Put(action,0x0C,p);
    assert(BodyActionVisibility::Dead(base,d,p,read)); // Live DieIngame death has no ragdoll.
    GameplayCameraFixture::Put(action,0x0C,p+1);assert(!BodyActionVisibility::Dead(base,d,p,read));
    GameplayCameraFixture::Put(action,0x0C,p);
    unsigned char funeral[0x680]{};
    GameplayCameraFixture::Put(data,0xA48,reinterpret_cast<std::uintptr_t>(funeral));
    GameplayCameraFixture::Put(funeral,0,base+0x3B074C);
    assert(!BodyActionVisibility::Dead(base,d,p,read)); // Requiem is not a death screen.
    GameplayCameraFixture::Put(data,0xA48,std::uintptr_t(0));
    GameplayCameraFixture::Put(player,0xFA4,1.f);assert(!BodyActionVisibility::Dead(base,d,p,read));
    GameplayCameraFixture::Put(action,4,0u);GameplayCameraFixture::Put(modifier,0x308,reinterpret_cast<std::uintptr_t>(ragdoll));
    GameplayCameraFixture::Put(player,0xFA4,0.f);ragdoll[0x21B]=0;assert(!BodyActionVisibility::Dead(base,d,p,read));
    ragdoll[0x21B]=1;GameplayCameraFixture::Put(player,0xFA4,NAN);assert(!BodyActionVisibility::Dead(base,d,p,read));
    assert(!BodyActionVisibility::Dead(base,d,p,failed));
    std::puts("Body action visibility: both eyes, corpse exclusion, native fallback, completion, unchanged actor state PASS");
}
