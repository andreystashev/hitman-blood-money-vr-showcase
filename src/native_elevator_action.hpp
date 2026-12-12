#pragma once
#include "game_address.hpp"
#include "native_traversal_movement.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace NativeElevatorAction {
struct Scene {
    std::uintptr_t victim=0,hatch=0;
    explicit operator bool()const{return victim&&hatch;}
};

// After 60C5F0 ends the player's 10000032 action, 6364F0 starts
// ZHM3ActorStrangleInElevator on that NPC with the same hatch at +A4.
// The victim's OnStart and OnUpdate steer the player's native camera.
template<class Read> std::uintptr_t VictimHatch(std::uintptr_t exe,std::uintptr_t victim,Read read,std::uintptr_t* ownedAction=nullptr){
    std::uintptr_t manager=0,action=0,table=0,owner=0,nameQuery=0,hatch=0;
    std::uint32_t id=0,name=0;unsigned char code[6]{};
    constexpr char expected[]="ZHM3ActorStrangleInElevator";
    char actual[sizeof(expected)]{};
    if(!victim||!read(victim+0x17C,manager)||!manager||!read(manager+4,action)||!action||
       !read(action+4,id)||id!=0x2000000Cu||!read(action+8,owner)||owner!=victim||
       !read(action,table)||table<GameAddress::At(exe,0x350000)||table>=GameAddress::At(exe,0x420000)||
       !read(table+0x20,nameQuery)||nameQuery<exe||nameQuery>=GameAddress::At(exe,0x350000)||
       !read(nameQuery,code)||code[0]!=0xB8||code[5]!=0xC3)return 0;
    std::memcpy(&name,code+1,sizeof(name));
    if(name<GameAddress::At(exe,0x350000)||name>=GameAddress::At(exe,0x420000)||
       !read(name,actual)||std::memcmp(actual,expected,sizeof(expected))||!read(action+0xA4,hatch))return 0;
    if(ownedAction)*ownedAction=action;
    return hatch;
}

struct Lease {
    std::uintptr_t player=0,scene=0;
    std::uint32_t seen=0;
    Scene last{};

    template<class Read> Scene Update(std::uintptr_t exe,std::uintptr_t who,std::uintptr_t level,std::uint32_t now,
        NativeTraversalMovement::CameraAction kind,std::uintptr_t action,Read read){
        using CameraAction=NativeTraversalMovement::CameraAction;
        if(!who||!level){*this={};return {};}
        if(who!=player||level!=scene){*this={};player=who;scene=level;}
        if(kind==CameraAction::ElevatorStrangle){
            Scene next{};
            if(!action||!read(action+0x14,next.victim)||!read(action+0x18,next.hatch)||!next||next.victim==who)return {};
            last=next;seen=now;return last;
        }
        if(kind!=CameraAction::None){last={};return {};}
        if(last){
            if(VictimHatch(exe,last.victim,read)==last.hatch){seen=now;return last;}
            // The engine can publish an empty action slot during its handoff.
            if(now-seen<=100)return last;
            last={};
        }
        // The camera may attach after the player-owned stage. On the roof,
        // the native player retains the exact NPC offered by the hatch.
        unsigned char roof=0;std::uintptr_t victim=0;
        if(read(who+0x137C,roof)&&roof==1&&read(who+0x1378,victim)&&victim&&victim!=who){
            const auto hatch=VictimHatch(exe,victim,read);
            if(hatch){last={victim,hatch};seen=now;return last;}
        }
        return {};
    }
};

struct VictimPose {
    std::uintptr_t player=0,scene=0,victim=0,hatch=0,locator=0,model=0,pullingAction=0;
    std::uint32_t seen=0,pullStarted=0;
    // Die_Elevator blends the last struggling pose into its held frame first.
    static constexpr std::uint32_t ReleaseDelay=350,LoweringTime=480;

    static float ArmWeight(std::uint32_t elapsed){
        if(elapsed<=ReleaseDelay)return 0;
        const float t=float(std::min(elapsed-ReleaseDelay,LoweringTime))/LoweringTime;
        return t*t*(3.f-2.f*t);
    }

    std::uint64_t Sample(std::uintptr_t rig)const{
        return rig?(std::uint64_t(pullStarted)<<32)|std::uint32_t(rig):0;
    }

    template<class Read> std::uintptr_t Update(std::uintptr_t exe,std::uintptr_t who,std::uintptr_t level,Scene action,std::uint32_t now,Read read){
        if(!who||!level||who!=player||level!=scene){*this={};player=who;scene=level;}
        if(action&&who&&level){
            std::uintptr_t rig=0,root=0,owner=0,nativeAction=0;
            unsigned phase=0;
            if(action.victim!=who&&VictimHatch(exe,action.victim,read,&nativeAction)==action.hatch&&
               read(nativeAction+0x14,phase)&&phase<=2){
                // 642040 advances phase when Garotte_01 finishes, starts
                // Die_Elevator in phase 1 and hands the body to physics in phase 2.
                if(!phase){model=0;return 0;}
                if(read(action.victim+4,root)&&root&&read(root+0x60,owner)&&owner==action.victim&&
                   read(action.victim+0x6C,rig)&&rig){
                    if(!model||victim!=action.victim||hatch!=action.hatch||pullingAction!=nativeAction)
                        pullStarted=phase==1?now:now-ReleaseDelay-LoweringTime;
                    pullingAction=nativeAction;
                    victim=action.victim;hatch=action.hatch;locator=root;model=rig;seen=now;
                    return model;
                }
            }
            if(action.victim!=victim||action.hatch!=hatch)model=0;
        }
        // The final pull can hand the same actor to ragdoll after the action
        // slot clears. Retain only that exact victim and rig through the blend.
        std::uintptr_t rig=0,root=0,owner=0;
        if(model&&now-seen<=850&&read(victim+4,root)&&root==locator&&read(root+0x60,owner)&&owner==victim&&
           read(victim+0x6C,rig)&&rig==model)return model;
        model=0;return 0;
    }
};
}
