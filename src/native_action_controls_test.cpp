#include "gameplay_camera.hpp"
#include "gameplay_camera_fixture.hpp"
#include "camera_anchor.hpp"
#include "native_reload_action.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <initializer_list>
int main(){
    unsigned char exe[1]{},data[0x6980]{},player[0x1100]{};
    GameplayCameraFixture f;f.Init(exe,data,player);
    const auto base=reinterpret_cast<std::uintptr_t>(exe),d=reinterpret_cast<std::uintptr_t>(data),p=reinterpret_cast<std::uintptr_t>(player);
    const auto read=[](std::uintptr_t address,auto& value){std::memcpy(&value,reinterpret_cast<void*>(address),sizeof(value));return true;};
    assert(GameplayCamera::Allowed(base,d,p,read)&&GameplayCamera::ControlsAllowed(base,d,p,read));
    unsigned char reloadManager[8]{},reloadAction[16]{};
    GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(reloadManager));
    GameplayCameraFixture::Put(reloadManager,4,reinterpret_cast<std::uintptr_t>(reloadAction));
    for(std::uint32_t id:{12u,13u,14u,15u}){
        GameplayCameraFixture::Put(reloadAction,4,id);
        assert(NativeReloadAction::SharedView(true,false,false,2,p,read));
        assert(!NativeReloadAction::SharedView(false,false,false,2,p,read)&&
            !NativeReloadAction::SharedView(true,true,false,2,p,read)&&
            !NativeReloadAction::SharedView(true,false,true,2,p,read)&&
            !NativeReloadAction::SharedView(true,false,false,3,p,read));
    }
    GameplayCameraFixture::Put(reloadAction,4,7u);assert(!NativeReloadAction::SharedView(true,false,false,2,p,read));
    GameplayCameraFixture::Put(player,0x17C,std::uintptr_t(0));
    GameplayCameraFixture::Put(f.controller,0xB8,reinterpret_cast<std::uintptr_t>(f.strategy));f.Mode(9);
    assert(GameplayCamera::Inspect(base,d,p,read)==GameplayCamera::State::Scope);
    GameplayCameraFixture::Put(f.controller,0xB8,std::uintptr_t(1));
    assert(!GameplayCamera::Allowed(base,d,p,read));
    GameplayCameraFixture::Put(f.controller,0xB8,reinterpret_cast<std::uintptr_t>(f.strategy));
    player[0xFF5]=1;assert(!GameplayCamera::ControlsAllowed(base,d,p,read));player[0xFF5]=0;f.Mode(2);
    player[0xFF5]=1;
    assert(!GameplayCamera::Allowed(base,d,p,read)&&GameplayCamera::ControlsAllowed(base,d,p,read));
    f.Mode(1);assert(GameplayCamera::ControlsAllowed(base,d,p,read));
    player[0x104D]=1;
    assert(GameplayCamera::NativeConsoleViewAllowed(base,d,p,read)&&!GameplayCamera::NativeTraversalAllowed(base,d,p,read));
    player[0x104D]=0;assert(GameplayCamera::NativeTraversalAllowed(base,d,p,read));
    f.controller[0x21]=4;assert(!GameplayCamera::NativeConsoleViewAllowed(base,d,p,read));f.controller[0x21]=5;
    player[0x104D]=1;
    player[0x88]=1;assert(!GameplayCamera::ControlsAllowed(base,d,p,read));player[0x88]=0;
    unsigned char manager[8]{},action[0x18]{};
    GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
    GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000002));player[0x88]=1;
    assert(GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000009));
    GameplayCameraFixture::Put(f.controller,0xB0,reinterpret_cast<std::uintptr_t>(f.strategy));f.Mode(7);
    assert(GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    assert(!GameplayCamera::ControlsAllowed(base,d,p,read)&&!GameplayCamera::Allowed(base,d,p,read));
    GameplayCameraFixture::Put(f.controller,0xB0,std::uintptr_t(1));assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    GameplayCameraFixture::Put(f.controller,0xB0,reinterpret_cast<std::uintptr_t>(f.strategy));
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000002));assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));f.Mode(1);
    assert(!GameplayCamera::ControlsAllowed(base,d,p,read)&&!GameplayCamera::Allowed(base,d,p,read));
    GameplayCameraFixture::Put(action,0,base+0x391964);GameplayCameraFixture::Put(action,0x0C,p);
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000006));
    assert(GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    assert(!GameplayCamera::ControlsAllowed(base,d,p,read)&&!GameplayCamera::Allowed(base,d,p,read));
    GameplayCameraFixture::Put(action,0x0C,p+1);assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    GameplayCameraFixture::Put(action,0x0C,p);GameplayCameraFixture::Put(action,0,std::uintptr_t(0));
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000001));
    assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));player[0x88]=0;
    f.controller[0x21]=4;assert(!GameplayCamera::ControlsAllowed(base,d,p,read));f.controller[0x21]=5;
    f.controller[0xC4]=0;assert(!GameplayCamera::ControlsAllowed(base,d,p,read));f.controller[0xC4]=1;
    for(int mode:{4,5,6,7,8,9}){f.Mode(mode);assert(!GameplayCamera::ControlsAllowed(base,d,p,read));}
    // Verified forced observation strategy belongs to this player controller.
    GameplayCameraFixture::Put(f.controller,0xA8,reinterpret_cast<std::uintptr_t>(f.strategy));
    f.Mode(4);assert(GameplayCamera::ControlsAllowed(base,d,p,read)&&!GameplayCamera::Allowed(base,d,p,read));
    GameplayCameraFixture::Put(action,4,GameplayCamera::PickLockId);
    GameplayCameraFixture::Put(action,0x0C,p);
    GameplayCameraFixture::Put(action,0x10,p);
    player[0x88]=1;
    assert(GameplayCamera::PickingLock(p,read)&&GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    assert(!GameplayCamera::ControlsAllowed(base,d,p,read)&&!GameplayCamera::Allowed(base,d,p,read));
    GameplayCameraFixture::Put(action,0x10,p+1);
    assert(!GameplayCamera::PickingLock(p,read)&&!GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    player[0x88]=0;
    player[0xFF5]=0;assert(!GameplayCamera::ControlsAllowed(base,d,p,read));player[0xFF5]=1;
    f.Mode(2);player[0xFF5]=0;
    GameplayCameraFixture::Put(action,0,base+0x391744);GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000003));
    GameplayCameraFixture::Put(action,0xC,p);
    assert(GameplayCamera::NativeActionViewAllowed(base,d,p,read)); // No fresh hands pose required during PushActor.
    GameplayCameraFixture::Put(action,0xC,p+1);assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    GameplayCameraFixture::Put(action,0xC,p);GameplayCameraFixture::Put(action,0,base+0x391964);
    assert(GameplayCamera::NativeActionViewAllowed(base,d,p,read)); // Verified native melee, ordinary camera.
    for(unsigned id:{6u,8u,9u,0x1000001Eu,0x10000026u}){
        GameplayCameraFixture::Put(action,4,id);assert(GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    }
    player[0x88]=1;assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));player[0x88]=0;
    GameplayCameraFixture::Put(action,0,std::uintptr_t(0));assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    f.Mode(4);player[0xFF5]=1;
    unsigned char geometry[0x54]{},parent[0x54]{},model[0x300]{},bones[0x60]{};
    GameplayCameraFixture::Put(player,4,reinterpret_cast<std::uintptr_t>(geometry));
    GameplayCameraFixture::Put(player,0x6C,reinterpret_cast<std::uintptr_t>(model));
    GameplayCameraFixture::Put(model,0x1FC,2);GameplayCameraFixture::Put(model,0x294,reinterpret_cast<std::uintptr_t>(bones));
    const float identity[9]{0,0,1,0,1,0,1,0,0};std::memcpy(geometry,identity,sizeof(identity));
    const float heading[9]{1,0,0,0,1,0,0,0,-1};float basis[9]{},position[3]{};
    assert(NativeActionCameraAnchor(p,read,heading,100,basis,position)&&position[1]==170);
    NativeActionView anchor;
    const float normal[12]{1,0,0,0,1,0,0,0,-1,3,148,7};
    const float tracking[3]{.2f,0,-.3f};assert(anchor.Remember(p,123,read,normal,tracking,20));
    float view[12]{},origin[3]{},drop=0;
    assert(anchor.Apply(p,123,read,100,view,origin,drop));
    assert(view[9]==3&&view[10]==148&&view[11]==7&&drop==20&&origin[0]==.2f&&origin[2]==-.3f);
    // Authored bones can be model-local, elsewhere in the scene, or rebuilt.
    // None should replace the last eye height or move the world camera.
    const float animatedBone[3]{10000,-5000,20000};std::memcpy(bones+0x24,animatedBone,sizeof(animatedBone));
    const float ground[3]{50,10,80};std::memcpy(geometry+0x24,ground,sizeof(ground));
    assert(anchor.Apply(p,123,read,100,view,origin,drop));
    assert(view[9]==53&&view[10]==158&&view[11]==87);
    assert(std::memcmp(view,heading,sizeof(heading))==0); // Native orbit changes are not read.
    const float rootTurned[9]{1,0,0,0,1,0,0,0,-1};std::memcpy(geometry,rootTurned,sizeof(rootTurned));
    assert(anchor.Apply(p,123,read,100,view,origin,drop));
    assert(std::fabs(view[0])<.0001f&&std::fabs(view[2]+1)<.0001f&&origin[0]==.2f);
    float heldBasis[9];std::memcpy(heldBasis,view,sizeof(heldBasis));
    std::memcpy(geometry,identity,sizeof(identity));
    const float strafeGround[3]{70,10,80};std::memcpy(geometry+0x24,strafeGround,sizeof(strafeGround));
    assert(anchor.Apply(p,123,read,100,view,origin,drop,false));
    assert(std::memcmp(heldBasis,view,sizeof(heldBasis))==0&&view[9]==73); // Fallback hostage view translates without auto-yaw.
    std::memcpy(geometry+0x24,ground,sizeof(ground));
    assert(anchor.Apply(p,123,read,100,view,origin,drop,false)&&view[9]==53);
    std::memcpy(geometry+0x24,animatedBone,sizeof(animatedBone));
    assert(anchor.Apply(p,123,read,100,view,origin,drop)&&view[9]==53&&view[10]==158&&view[11]==87);
    GameplayCameraFixture::Put(geometry,0x50,reinterpret_cast<std::uintptr_t>(geometry));
    assert(!ReadActorWorldRoot(p,read,basis,position)); // Corrupt parent cycle.
    assert(anchor.Apply(p,123,read,100,view,origin,drop)&&view[9]==53); // Hold coherent view.
    GameplayCameraFixture::Put(geometry,0x50,reinterpret_cast<std::uintptr_t>(parent));
    std::memcpy(geometry,identity,sizeof(identity));std::memcpy(geometry+0x24,ground,sizeof(ground));
    std::memcpy(parent,rootTurned,sizeof(rootTurned));
    const float parentPosition[3]{100,200,300};std::memcpy(parent+0x24,parentPosition,sizeof(parentPosition));
    assert(ReadActorWorldRoot(p,read,basis,position));
    assert(position[0]==180&&position[1]==210&&position[2]==250); // Local→parent world composition.
    assert(std::memcmp(basis,rootTurned,sizeof(basis))==0);
    assert(!anchor.Apply(p,124,read,100,view,origin,drop)); // Recenter cannot reuse old tracking origin.
    assert(!anchor.Apply(p+1,123,read,100,view,origin,drop));
    anchor.Reset();assert(!anchor.Apply(p,123,read,100,view,origin,drop));
    f.Mode(3);assert(!GameplayCamera::ControlsAllowed(base,d,p,read));
    f.Mode(2);GameplayCameraFixture::Put(f.controller,0x98,std::uintptr_t(1));
    assert(!GameplayCamera::ControlsAllowed(base,d,p,read));
    std::puts("Native action controls: forced main player view keeps input; authored pose, cinematic, scope and foreign strategies stay gated PASS");
}
