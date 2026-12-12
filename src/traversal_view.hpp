#pragma once
#include "finisher_view.hpp"
#include "scripted_camera.hpp"
#include "native_traversal_movement.hpp"

// The console traversal camera briefly hands its player camera to the
// positional strategy while entering/leaving a pipe or ledge. That handoff
// has no player action object and is not a new cinematic scene.
namespace TraversalView {
inline ScriptedCamera::View Select(std::uintptr_t traversal,ScriptedCamera::View native){
    return traversal?ScriptedCamera::View::FirstPerson:native;
}
inline bool CanPair(ScriptedCamera::View view,bool firstPersonTraversal,bool nativeSinglePass=false){
    return !nativeSinglePass&&
        (view==ScriptedCamera::View::None||(view==ScriptedCamera::View::FirstPerson&&firstPersonTraversal));
}
template<class Reader> bool Excluded(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    // The shield also locks the native console camera without being a traversal.
    // Its paired pose stays active after the entry action leaves the queue.
    return NativeHostageAction::Owns(exe,player,read)||
        ScriptedCamera::PlayerDialog(exe,data,player,read)||ScriptedCamera::CutsequenceDepth(exe,read)||
        NativeCloset::Observation(exe,data,player,read)||FinisherView::Action(exe,data,player,read)||
        GameplayCamera::Personal(exe,player,read)!=GameplayCamera::PersonalAction::None;
}
struct Native {
    std::uintptr_t controller=0,camera=0,direct=0;
    bool valid=false,positional=false,ordinary=false,handoff=false;
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    unsigned pipePhase=0;
};
template<class Reader> Native Inspect(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    Native out{};std::uintptr_t table=0,owned=0,current=0,expected=0,manager=0,action=0;
    int mode=0;unsigned char ready=0,active=0,forced=0,cinematic=0,toggle=0;std::uint32_t flags=0,id=0;
    if(!exe||!data||!player||!read(player+0xB50,out.controller)||!out.controller||
       !read(out.controller,table)||table!=GameAddress::At(exe,0x38D99C)||
       !read(out.controller+0x21,ready)||!read(out.controller+0xC4,active)||
       !read(out.controller+0xD0,mode)||!read(data+0x6978,out.camera)||!out.camera||
       !read(out.controller+0x24,owned)||owned!=out.camera||
       !read(out.controller+0x98,current)||!current||!read(out.camera+0x2C,flags)||
       (flags&0x04000001u)!=0x04000000u||!read(player+0xFF5,forced)||
       !read(player+0x88,cinematic)||!read(player+0x104D,toggle)||
       !read(player+0x17C,manager)||(manager&&(!read(manager+4,action)||(action&&!read(action+4,id)))))return out;
    const unsigned slot=mode==1?0xA4:mode==2?0xA0:(mode==4||mode==5)?0xA8:mode==7?0xB0:0;
    if(!slot||!read(out.controller+slot,expected)||!expected)return out;
    const auto actionPose=NativeTraversalMovement::ActionPose(NativeTraversalMovement::ClassifyCameraAction(exe,player,action,id,read));
    out.movement=actionPose!=NativeTraversalMovement::Kind::None?actionPose:NativeTraversalMovement::Read(exe,player,read);
    out.pipePhase=NativeTraversalMovement::AnimationPhase(player,out.movement,read);
    if(out.movement==NativeTraversalMovement::Kind::None&&mode==1&&!cinematic&&!id&&
       NativeTraversalMovement::FenceApproach(player,read)){
        out.movement=NativeTraversalMovement::Kind::Fence;
        out.pipePhase=9;
    }
    const bool fenceEntry=out.movement==NativeTraversalMovement::Kind::Fence&&NativeTraversalMovement::FenceTransition(out.pipePhase);
    if((ready!=5||!active)&&!fenceEntry)return out;
    if(current!=expected){
        out.handoff=!cinematic&&!id;
        if(out.movement==NativeTraversalMovement::Kind::None)return out;
        bool owned=false;
        for(unsigned candidate:{0xA0u,0xA4u,0xA8u,0xB0u}){
            std::uintptr_t strategy=0;
            if(read(out.controller+candidate,strategy)&&current==strategy){owned=true;break;}
        }
        if(!owned&&!fenceEntry)return out;
    }
    out.valid=true;
    // ClimbOnto/PullUp often retain camera mode2 with no action object at
    // all. Their exact player-owned movement is the authority for the whole
    // authored transition, including its first and final ordinary-camera frames.
    out.direct=out.movement!=NativeTraversalMovement::Kind::None?player:
        FinisherView::Traversal(exe,data,player,read);
    out.positional=mode==7&&!cinematic&&!id;
    out.ordinary=mode==2&&!forced&&!cinematic&&toggle&&!id;
    return out;
}
inline bool FirstPerson(NativeTraversalMovement::Kind kind,bool ledgeEnabled,unsigned pipePhase=0,bool extended=false){
    using Kind=NativeTraversalMovement::Kind;
    if(NativeTraversalMovement::Lateral(kind))return ledgeEnabled;
    return kind==Kind::ClimbOnto||kind==Kind::PullUp||(kind==Kind::Pipe&&NativeTraversalMovement::PipeTransition(pipePhase))||
        (extended&&(kind==Kind::Pipe||kind==Kind::Ladder||kind==Kind::Fence||kind==Kind::Obstacle||kind==Kind::Window||kind==Kind::Balcony||
                   NativeTraversalMovement::ActionPose(kind)));
}
template<class Reader> bool LeftClimbingAttachment(std::uintptr_t player,NativeTraversalMovement::Kind movement,Reader read){
    using Kind=NativeTraversalMovement::Kind;
    if(!player||(movement!=Kind::Ladder&&movement!=Kind::Pipe&&movement!=Kind::Fence))return false;
    struct HandSlot {std::uint32_t ref;unsigned char active,pad[3];std::uint32_t bone;};
    HandSlot slot{};std::uintptr_t modifier=0;unsigned count=0;
    if(!read(player+0x328,slot)||!slot.ref||slot.active!=1||slot.bone!=32||
       !read(player+0x84,modifier)||!modifier||!read(modifier+0x14,count)||count>12)return false;
    for(unsigned i=0;i<count;++i){
        std::uint32_t attachment[2]{};
        if(!read(modifier+0x18+i*0x38,attachment))return false;
        if(attachment[0]==slot.ref&&attachment[1]==slot.bone)return true;
    }
    return false;
}
// Geometry consumes the view actually rendered by RootHook, including its
// exit fade. Re-reading native movement here used to hide the actor while
// the observer camera was still following the last frames of that movement.
struct RenderedBody {
    std::uintptr_t player=0,scene=0;std::uint32_t reference=0;bool active=false,eye=false,climbingArms=false,jumping=false;
    void Publish(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,bool observer,float blend,bool firstPerson=false,bool keepClimbingArms=false,bool balconyJump=false){
        player=who;scene=level;reference=zero;
        active=who&&level&&zero&&observer&&std::isfinite(blend)&&blend>0;
        eye=who&&level&&zero&&firstPerson;
        climbingArms=eye&&keepClimbingArms;
        jumping=eye&&balconyJump;
    }
    bool Hide(std::uintptr_t who)const{return eye&&player==who;}
    bool Visible(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero)const{
        return active&&player==who&&scene==level&&reference==zero;
    }
};
struct Lease {
    std::uintptr_t player=0,scene=0,controller=0,camera=0,owner=0;
    std::uint32_t reference=0,strongTick=0,ordinaryTick=0,pauseTick=0;
    bool ordinarySeen=false,paused=false;
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    unsigned pipePhase=0;
    void Reset(){*this={};}
    std::uintptr_t Update(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,std::uint32_t now,
                          const Native& native,bool hold=false,bool exclude=false){
        if(!who||!level||!zero||exclude){Reset();return 0;}
        if(player!=who||scene!=level||reference!=zero){Reset();player=who;scene=level;reference=zero;}
        // A pause/menu never authorizes a tracked world view, but does not
        // consume the short handoff timeout of an already verified traversal.
        if(hold){if(!paused){pauseTick=now;paused=true;}return 0;}
        if(paused){const auto gap=now-pauseTick;strongTick+=gap;if(ordinarySeen)ordinaryTick+=gap;paused=false;}
        if(!native.valid){
            // A strategy switch can momentarily expose mismatched current /
            // expected pointers. Keep only the same verified camera briefly;
            // no different camera or dialogue may borrow this handoff.
            if(native.handoff&&owner&&controller==native.controller&&camera==native.camera&&now-strongTick<=100)return owner;
            Reset();return 0;
        }
        if(native.direct){
            if(native.movement==NativeTraversalMovement::Kind::Pipe){
                if(native.pipePhase||pipePhase<3||pipePhase>4)pipePhase=native.pipePhase;
            }else if(native.movement!=NativeTraversalMovement::Kind::None)pipePhase=native.pipePhase;
            if(native.movement!=NativeTraversalMovement::Kind::None)movement=native.movement;
            else if(native.direct!=owner)movement=NativeTraversalMovement::Kind::None;
            controller=native.controller;camera=native.camera;owner=native.direct;
            strongTick=now;ordinarySeen=false;return owner;
        }
        if(!owner||controller!=native.controller||camera!=native.camera){Reset();return 0;}
        if(NativeTraversalMovement::ActionPose(movement)){Reset();return 0;}
        if(native.ordinary){
            if(!ordinarySeen){ordinaryTick=now;ordinarySeen=true;}
            if(now-ordinaryTick<250&&now-strongTick<=5000)return owner;
            Reset();return 0;
        }
        ordinarySeen=false;
        if(native.positional&&now-strongTick<=5000)return owner;
        Reset();return 0;
    }
};
}
