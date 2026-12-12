#pragma once
#include "game_address.hpp"
#include "gameplay_camera.hpp"
#include "native_melee_action.hpp"
#include <cmath>

// ZHM3Hitman::WantViewPrimHide (5EB2C0, vtable+E8) is a render query,
// not HideRecursive: suppress only this actor's primitives, without changing
// geometry flags, animation, physics or the corpse attached to the action.
// ZTie uses its own query (580410). Player+FD8 is the exact current tie:
// native 5F3A3B loads this pointer before calling HideTie at 580470.
namespace BodyActionVisibility {
// Same active ragdoll chain as GameUI; health disambiguates a corpse from
// other physics states. Requiem's live funeral body is explicitly excluded.
template<class Reader>
bool Dead(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    std::uintptr_t modifier=0,ragdoll=0;unsigned char active=0;float health=1;
    if(!data||!player||Requiem::Read(exe,data,read)!=Requiem::Phase::None||
        !read(player+0xFA4,health)||!std::isfinite(health)||health>0)return false;
    // ZHitmanActionDieIngame keeps an animated body through last stand and
    // final death. Its ragdoll pointer can remain null throughout both phases.
    std::uintptr_t manager=0,action=0,table=0,owner=0;unsigned id=0;
    if(read(player+0x17C,manager)&&manager&&read(manager+4,action)&&action&&
       read(action,table)&&table==GameAddress::At(exe,0x3932CC)&&read(action+4,id)&&id==0x1000003Eu&&
       read(action+0x0C,owner)&&owner==player)return true;
    return
        read(player+0x84,modifier)&&modifier&&read(modifier+0x308,ragdoll)&&ragdoll&&
        read(ragdoll+0x21B,active)&&active;
}
// Native 5EB2C0 uses player+104C's FPS mask even after the camera starts
// observing the corpse. Select only third-person parts for that render query;
// never persist visibility bits or include the separate FPS arms.
inline bool DeathPrimitive(unsigned flags,bool part){return part&&!(flags&1u);}
inline bool InventoryArm(bool inventory,bool mainPass,bool own,bool part,unsigned flags){
    return inventory&&mainPass&&own&&part&&(flags&0x80u)&&!(flags&1u);
}
inline bool UseVRPolicy(bool firstPerson,bool nativeActions,bool hostage){return firstPerson&&(nativeActions||hostage);}
inline bool PhysicalGripView(bool firstPerson,bool mainPass,bool gameplay,bool held){
    return firstPerson&&mainPass&&gameplay&&held;
}

template<class Reader>
bool OwnTie(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t geometry,Reader read) {
    if(!player||!geometry)return false;
    std::uintptr_t tie=0,table=0;
    return read(player+0xFD8,tie)&&tie==geometry&&read(tie,table)&&table==GameAddress::At(exe,0x3828CC);
}
template<class Reader>
bool DisguiseTie(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t geometry,bool vrView,bool includePass,Reader read){
    std::uintptr_t current=0,original=0;
    return vrView&&includePass&&OwnTie(exe,player,geometry,read)&&
        read(player+0xFD0,current)&&current&&read(player+0xFD4,original)&&original&&current!=original;
}
template<class Reader>
bool OwnGeometry(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t geometry,Reader read) {
    return player&&geometry&&(geometry==player||OwnTie(exe,player,geometry,read));
}
template<class Reader,class NativeQuery>
bool Query(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,
           std::uintptr_t geometry,bool vrView,Reader read,NativeQuery native,[[maybe_unused]] unsigned flags=0) {
    if(vrView&&OwnGeometry(exe,player,geometry,read)&&NativeHostageAction::Owns(exe,player,read)&&
       GameplayCamera::Allowed(exe,data,player,read))
        return geometry==player?native():true; // Per-part VR classifier owns arms; keep tie hidden.
    std::uintptr_t manager=0,action=0;std::uint32_t id=0;
    if(vrView&&OwnGeometry(exe,player,geometry,read)&&
       read(player+0x17C,manager)&&manager&&read(manager+4,action)&&action&&
       read(action+4,id)&&(id==0x10000009u||NativeMeleeAction::Owned(exe,player,action,read))&&
       (GameplayCamera::NativeActionViewAllowed(exe,data,player,read)||
        (NativeMeleeAction::Owned(exe,player,action,read)&&GameplayCamera::Allowed(exe,data,player,read))))return true;
    return native();
}
}
