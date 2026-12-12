#pragma once
#include "game_address.hpp"
#include "native_melee_action.hpp"
#include "native_hostage_action.hpp"
#include "requiem.hpp"
#include "native_closet.hpp"
#include <cstdint>
#include <cstring>

// Verified ZHM3Camera ownership/strategy slots (5DF170 SetCameraMode).
// +88 alone misses dialog/positional cameras and forced third-person actions.
namespace GameplayCamera {
enum class State { Unknown, Player, Scope, Scripted };
constexpr std::uint32_t PickLockId=0x10000005u;
enum class PersonalAction : unsigned {None,PickLock,ChangeClothes,UseKeyCard,ElectricalPanel};
template<class Reader> bool OwnsPickLock(std::uintptr_t player,std::uintptr_t action,Reader read){
    // ZHitmanActionPickLock (retail 606A50) records the player in the
    // common +0C owner slot and the actor doing the animation at +10.
    std::uint32_t id=0;std::uintptr_t owner=0,actor=0;
    return player&&action&&read(action+4,id)&&id==PickLockId&&
        read(action+0x0C,owner)&&owner==player&&read(action+0x10,actor)&&actor==player;
}
template<class Reader> bool PickingLock(std::uintptr_t player,Reader read){
    std::uintptr_t manager=0,action=0;
    return player&&read(player+0x17C,manager)&&manager&&read(manager+4,action)&&OwnsPickLock(player,action,read);
}
template<class Reader> bool ActionTable(std::uintptr_t exe,std::uintptr_t table,std::uintptr_t constructorStore,Reader read){
    // MOV [EAX], imm32 in the verified constructor. Resolve its operand on
    // the loaded profile because the neighboring vtables are not a fixed RVA block.
    const auto address=GameAddress::At(exe,constructorStore);
    unsigned char code[6]{};std::uint32_t expected=0;
    if(!table||table<exe+0x340000||table>=exe+0x420000||!address||
       !read(address,code)||code[0]!=0xC7||code[1]!=0)return false;
    std::memcpy(&expected,code+2,sizeof(expected));
    return table==expected;
}
template<class Reader> PersonalAction Personal(std::uintptr_t exe,std::uintptr_t player,Reader read){
    std::uintptr_t manager=0,action=0,owner=0,table=0;
    std::uint32_t id=0;
    if(!player||!read(player+0x17C,manager)||!manager||!read(manager+4,action)||!action||
       !read(action+4,id)||!read(action+0xC,owner)||owner!=player||!read(action,table))return PersonalAction::None;
    // These subclasses are in the same native vtable block as ZLnkAction.
    // The block has a different image RVA on Steam and retail profiles.
    const auto actions=GameAddress::At(exe,0x3915F4);
    if(!actions)return PersonalAction::None;
    if(id==PickLockId&&table==actions+0x248&&OwnsPickLock(player,action,read))return PersonalAction::PickLock;
    // UseKeyCard (609FC0), UseSwitch (60B1E0) and BreakUtilBox (60BCA0)
    // each own an authored animation under the player's action manager.
    if(id==0x1000000Fu&&ActionTable(exe,table,0x209FCD,read))return PersonalAction::UseKeyCard;
    if((id==0x10000024u&&ActionTable(exe,table,0x20B204,read))||
       (id==0x10000027u&&ActionTable(exe,table,0x20BCC0,read)))return PersonalAction::ElectricalPanel;
    // Constructors 606500 (outfit on the ground) and 606420 (from a body).
    if((id==0x10000001u&&table==actions+0xD8)||(id==0x10000002u&&table==actions+0x68))return PersonalAction::ChangeClothes;
    return PersonalAction::None;
}
template<class Reader> State Inspect(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read,bool nativeControls=false,bool nativeRender=false) {
    if(Requiem::Read(exe,data,read)!=Requiem::Phase::None)return State::Scripted;
    std::uintptr_t controller=0,table=0,camera=0,owned=0,current=0,expected=0;
    std::int32_t mode=0;unsigned char forced=0;
    if(!data||!player||!read(player+0xB50,controller)||!controller||!read(controller,table)||
       table!=GameAddress::At(exe,0x38D99C)||!read(controller+0xD0,mode)||!read(data+0x6978,camera)||!camera||
       !read(controller+0x24,owned)||!read(player+0xFF5,forced))return State::Unknown;
    // The ordinary player controller's forced observation view is used by
    // native interactions. It can receive controls, while its arms stay native.
    const bool hostage=NativeHostageAction::Owns(exe,player,read);
    const bool closet=NativeCloset::Observation(exe,data,player,read);
    const bool observation=((nativeControls||hostage)&&forced&&mode==4)||(closet&&(mode==4||mode==5));
    std::uintptr_t actionManager=0,nativeAction=0;std::uint32_t nativeActionId=0;
    const bool bodyRender=nativeRender&&forced&&mode==7&&read(player+0x17C,actionManager)&&actionManager&&
        read(actionManager+4,nativeAction)&&nativeAction&&read(nativeAction+4,nativeActionId)&&nativeActionId==0x10000009u;
    if(mode!=1&&mode!=2&&mode!=3&&mode!=9&&!observation&&!bodyRender)return State::Scripted;
    if(owned!=camera)return State::Scripted;
    if(forced){
        unsigned char ready=0,active=0,cinematic=0;
        if((!nativeControls&&!hostage&&!closet)||mode==3||mode==9||!read(controller+0x21,ready)||ready!=5||
           !read(controller+0xC4,active)||!active||!read(player+0x88,cinematic))return State::Scripted;
        if(cinematic&&!hostage&&!closet){
            // Clothes change owns an animation but can keep a stable VR view.
            // This rendering exception must never enable controls or arm IK.
            std::uintptr_t manager=0,action=0;std::uint32_t actionId=0;
            if(!nativeRender||!read(player+0x17C,manager)||!manager||!read(manager+4,action)||!action||
               !read(action+4,actionId)||(actionId!=0x10000002u&&actionId!=0x10000009u&&
               !OwnsPickLock(player,action,read)&&!NativeMeleeAction::Owned(exe,player,action,read)))return State::Scripted;
        }
    }
    // Native SetCameraMode(7), 5DF225, selects the disposal strategy at B0.
    // This is a rendering exception only: controls and IK still reject mode7.
    const auto slot=mode==9?0xB8:mode==7?0xB0:mode==1?0xA4:mode==2?0xA0:(mode==4||(closet&&mode==5))?0xA8:0x9C;
    if(!read(controller+0x98,current)||!read(controller+slot,expected)||!current||!expected)return State::Unknown;
    if(current!=expected)return State::Scripted;
    return mode==3||mode==9?State::Scope:State::Player;
}
// A forced ordinary player camera is used for body dragging and other native
// actions. Allow normal controls while leaving their authored arm pose alone.
// Dialog/event/positional strategies and scope takeovers remain excluded.
template<class Reader> bool ControlsAllowed(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read) {
    const auto state=Inspect(exe,data,player,read,true);return state==State::Player||state==State::Scope;
}
template<class Reader> bool Allowed(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read) {
    const auto state=Inspect(exe,data,player,read);return state==State::Player||state==State::Scope;
}
// Ledges/climbing can keep the ordinary console strategy with no action
// object and FF5 clear. Native camera switching is explicitly disabled at
// player+104D while its traversal controller owns movement. This is a render
// and input-frame classification, never permission to force engine FPS mode.
template<class Reader> bool NativeConsoleViewAllowed(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    if(Inspect(exe,data,player,read,true)!=State::Player)return false;
    std::uintptr_t controller=0;int mode=0;unsigned char ready=0,active=0,cinematic=1;
    return read(player+0xB50,controller)&&controller&&read(controller+0xD0,mode)&&mode==1&&
        read(controller+0x21,ready)&&ready==5&&read(controller+0xC4,active)&&active&&
        read(player+0x88,cinematic)&&!cinematic;
}
template<class Reader> bool NativeTraversalAllowed(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    unsigned char toggle=1;
    return NativeConsoleViewAllowed(exe,data,player,read)&&read(player+0x104D,toggle)&&!toggle;
}
template<class Reader> bool NativeActionViewAllowed(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read) {
    unsigned char forced=0;
    if(!player||!read(player+0xFF5,forced))return false;
    if(!forced&&!PickingLock(player,read)){
        std::uintptr_t manager=0,action=0,table=0,owner=0;std::uint32_t id=0;
        if(!read(player+0x17C,manager)||!manager||!read(manager+4,action)||!action)return false;
        // Any active native player action can suspend pose publication while
        // retaining its ordinary camera (pickup6, holster8, combat10000026).
        // The player's action manager and verified camera strategy own this
        // render-only lease. A verb whitelist leaves another frozen interval
        // whenever the game selects a different action in the same camera.
        unsigned char cinematic=1;
        if(!read(action,table)||table<GameAddress::At(exe,0x340000)||table>=GameAddress::At(exe,0x410000)||!read(action+4,id)||!id||
           !read(player+0x88,cinematic)||cinematic)return false;
        if((id&0xF0000000u)==0x10000000u&&(!read(action+0xC,owner)||owner!=player))return false;
    }
    return Inspect(exe,data,player,read,true,true)==State::Player;
}
}
