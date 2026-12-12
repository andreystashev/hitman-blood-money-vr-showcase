#include "view_transition.hpp"
#include "traversal_controls.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <limits>
#include <map>
#include <type_traits>
int main(){
    HeadPose head{},reference{};head.valid=reference.valid=true;head.tick=reference.tick=20;
    TrackingReference::Yaw(2.9f,&head.r[0][0]);TrackingReference::Yaw(.2f,&reference.r[0][0]);
    reference.p[0]=.3f;reference.p[1]=1.7f;reference.p[2]=-.4f;
    assert(ViewTransition::Align(head,reference));
    assert(!std::memcmp(head.r,reference.r,sizeof(head.r))&&reference.tick!=20);
    assert(reference.p[0]==.3f&&reference.p[1]==1.7f&&reference.p[2]==-.4f);
    const auto saved=reference;head.valid=false;
    assert(!ViewTransition::Align(head,reference)&&!std::memcmp(&saved,&reference,sizeof(saved)));
    const auto unchangedReference=reference;
    ViewTransition::Gate gate;
    assert(!gate.Tick(1,2,false,false,true,1,100)); // Loading does not arm or align anything.
    assert(!gate.Tick(1,2,false,true,true,1,200)); // Scene entry never blocks normal walking.
    assert(!gate.Tick(1,2,true,false,true,1,300)); // Pipe/ledge mode1: authored axes remain usable.
    assert(!gate.Tick(1,2,false,false,true,1,320)); // Intermediate mode2 with action/toggle locked is not an exit.
    assert(!gate.Tick(1,2,true,false,true,1,340));
    assert(gate.Tick(1,2,false,true,true,1,350)); // First permitted native FPS frame blocks immediately.
    assert(gate.blockMove); // No 400ms window before a renderer-owned alignment call.
    HeadPose exitHead{},exitZero{};exitHead.valid=exitZero.valid=true;exitHead.tick=1100;exitZero.tick=1000;
    TrackingReference::Yaw(3.14159265f,&exitHead.r[0][0]);TrackingReference::Yaw(0,&exitZero.r[0][0]);
    exitZero.p[0]=.3f;exitZero.p[1]=1.2f;exitZero.p[2]=-.4f;
    unsigned aligns=0;
    const auto align=[&](std::uintptr_t who,std::uintptr_t scene,bool fresh){
        return gate.Align(who,scene,fresh,[&](auto,auto){++aligns;return ViewTransition::Align(exitHead,exitZero);});
    };
    assert(gate.alignPending&&!align(2,2,true)&&!align(1,3,true)&&!align(1,2,false)&&aligns==0);
    assert(align(1,2,true)&&aligns==1&&!align(1,2,true));
    assert(exitZero.tick==1100&&exitZero.p[0]==.3f&&exitZero.p[1]==1.2f&&exitZero.p[2]==-.4f);
    float alignedYaw=0;assert(TrackingReference::Heading(&exitZero.r[0][0],alignedYaw)&&std::fabs(std::fabs(alignedYaw)-3.14159265f)<.0001f);
    assert(gate.Tick(1,2,false,true,true,1,400)); // Held stick stays blocked.
    assert(gate.Tick(1,2,true,false,true,1,450)); // Re-entry cannot release the held command.
    assert(gate.Tick(1,2,true,false,false,0,460)); // Stale/untracked neutral cannot rearm.
    assert(gate.Tick(0,0,false,true,true,0,470)); // Missing identity cannot unlock a retained exit.
    assert(gate.Tick(1,2,false,true,true,std::numeric_limits<float>::quiet_NaN(),480));
    assert(!gate.Tick(1,2,false,true,true,0,490)); // Fresh raw neutral immediately rearms movement.
    assert(!gate.alignPending); // A lingering observer frame cannot request a second alignment.
    assert(!gate.Tick(1,2,false,true,true,1,1250)); // Ordinary frames cannot retrigger the exit.
    assert(!gate.Tick(1,2,false,false,true,1,1300)); // Reload/native action without traversal is unaffected.
    assert(!gate.Tick(1,2,false,true,true,1,1400));
    assert(!std::memcmp(&unchangedReference,&reference,sizeof(reference))); // No automatic tracking mutation.

    assert(!gate.Tick(1,2,true,false,true,0,1500));
    assert(gate.Tick(1,2,false,true,false,0,1600)); // Exit protection starts even when tracking is temporarily stale.
    assert(!gate.Tick(1,2,false,true,true,0,1601));
    assert(!gate.Tick(1,2,false,true,true,1,2300));
    assert(!gate.Tick(1,2,true,false,true,1,2400));
    assert(gate.Tick(1,2,false,true,true,1,2500));
    assert(!gate.Tick(1,3,false,true,true,1,2510)); // New mission clears only the old movement lease.
    assert(!gate.Tick(2,3,false,true,true,1,2520)); // New player also starts with usable native movement.

    ViewTransition::Gate wrapping;
    assert(!wrapping.Tick(1,2,true,false,true,1,UINT32_MAX-100));
    assert(wrapping.Tick(1,2,false,true,true,1,UINT32_MAX-50));
    assert(!wrapping.Tick(1,2,false,true,true,0,0));
    ViewTransition::Gate ordinaryCamera;
    assert(!ordinaryCamera.Tick(1,2,true,true,true,1,100));
    assert(!ordinaryCamera.alignPending); // Camera mode2 alone cannot finish an owned movement.
    assert(ordinaryCamera.Tick(1,2,false,true,true,1,120)&&ordinaryCamera.alignPending);

    using Kind=NativeTraversalMovement::Kind;
    constexpr std::uintptr_t exe=0x400000,player=0x1000000,movement=0x2000000;
    std::map<std::uintptr_t,std::uintptr_t> memory{{player,GameAddress::At(exe,0x390E8C)}, {player+0x654,movement}};
    const auto read=[&](std::uintptr_t at,auto& value){
        using Value=std::remove_reference_t<decltype(value)>;
        if constexpr(std::is_array_v<Value>){
            if(at!=player+0x5D0)return false;
            for(unsigned i=0;i<std::extent_v<Value>;++i){
                const auto found=memory.find(at+4*i);
                value[i]=found==memory.end()?0:found->second;
            }
        }else{
            const auto found=memory.find(at);if(found==memory.end())return false;
            value=static_cast<Value>(found->second);
        }
        return true;
    };
    for(Kind kind:{Kind::Ledge,Kind::WallHug,Kind::ClimbOnto,Kind::Obstacle,Kind::Window,Kind::PullUp,Kind::Ladder,Kind::Pipe,Kind::Balcony}){
        const auto slot=player+0x5D0+4*static_cast<unsigned>(kind);memory[slot]=movement;
        assert(NativeTraversalMovement::Read(exe,player,read)==kind);memory.erase(slot);
    }
    memory[player+0x5D0+3*4]=movement;
    assert(!NativeTraversalMovement::Owns(exe,player,read)); // Door/card/clothes camera is not traversal.
    memory[player+0x5D0+14*4]=movement+1;
    assert(!NativeTraversalMovement::Owns(exe,player,read)); // A foreign movement cannot borrow an owned slot.
    memory[player]=0;memory[player+0x5D0+14*4]=movement;
    assert(!NativeTraversalMovement::Owns(exe,player,read));

    TraversalControls::Axes axes;
    for(Kind kind:{Kind::Ledge,Kind::WallHug}){
        float stick[]{-1.f,.7f};axes.Apply(1,2,3,kind,true,0,stick);
        assert(stick[0]==-1&&stick[1]==.7f);
        stick[0]=-1;axes.Apply(1,2,3,kind,true,3.14159265f,stick);
        assert(stick[0]==1&&stick[1]==.7f); // Facing the actor reverses only lateral command.
        stick[0]=-1;axes.Apply(1,2,3,kind,true,1.5707963f,stick);
        assert(stick[0]==1); // End-on view preserves the established sign.
        stick[0]=-1;axes.Apply(1,2,3,kind,false,0,stick);
        assert(stick[0]==1); // A stale render sample cannot flip a held command.
    }
    float next[]{-1,1};axes.Apply(1,2,3,Kind::Ledge,false,0,next);
    assert(next[0]==-1&&next[1]==1); // The previous movement's observer sign is discarded.
    for(Kind kind:{Kind::Ladder,Kind::Pipe,Kind::Window,Kind::Obstacle,Kind::None}){
        float stick[]{-.8f,1.f};axes.Apply(1,2,3,kind,true,3.14159265f,stick);
        assert(stick[0]==-.8f&&stick[1]==1); // Look direction never reverses pipe up/down or window input.
    }
    float reset[]{-1,0};axes.Apply(1,3,3,Kind::Ledge,false,0,reset);assert(reset[0]==-1);
    {
        ViewTransition::ContainerResume resume;
        assert(!resume.Tick(1,2,true,false,true,100));
        assert(!resume.Tick(1,2,false,false,true,120));
        assert(resume.Tick(1,2,false,true,true,130));
        assert(resume.Tick(1,2,false,true,true,174));
        assert(!resume.Tick(1,2,false,true,true,175));
        assert(!resume.Tick(1,2,true,false,true,200));
        assert(!resume.Tick(1,3,false,true,true,210));
    }
    std::puts("Traversal controls: exact movement kinds, observer horizontal axes, authored vertical input, one-shot exit alignment and immediate fresh-neutral rearm PASS");
}
