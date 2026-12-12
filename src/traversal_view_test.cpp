#include "traversal_view.hpp"
#include "native_elevator_action.hpp"
#include "action_view_controls.hpp"
#include "traversal_observer.hpp"
#include "observer_collision.hpp"
#include "traversal_orbit.hpp"
#include "traversal_controls.hpp"
#include "head_locomotion.hpp"
#include <cassert>
#include <cstdio>
#include <map>
#include <limits>
#include <vector>

namespace {
struct OrbitWorld {
    struct Box {float low[3],high[3];};
    std::vector<Box> walls;
    unsigned calls=0;bool blocked=false,invalid=false;float fraction=1;
    static ObserverCollision::Hit Probe(const float* start,const float* end,void* user){
        auto& world=*static_cast<OrbitWorld*>(user);++world.calls;
        if(world.invalid)return {};
        if(world.blocked)return {true,true,world.fraction};
        double first=1;bool hit=false;
        for(const auto& box:world.walls){
            double entry=0,exit=1;bool overlaps=true;
            for(unsigned a=0;a<3;++a){
                const double delta=double(end[a])-start[a];
                if(std::fabs(delta)<.000001){if(start[a]<box.low[a]||start[a]>box.high[a])overlaps=false;continue;}
                double entryTime=(box.low[a]-start[a])/delta,exitTime=(box.high[a]-start[a])/delta;
                if(entryTime>exitTime)std::swap(entryTime,exitTime);entry=std::max(entry,entryTime);exit=std::min(exit,exitTime);
                if(entry>exit)overlaps=false;
            }
            if(overlaps&&entry<=exit){hit=true;first=std::min(first,entry);}
        }
        return {true,hit,float(first)};
    }
};
void OrbitChecks(){
    const float focus[3]{0,100,0},nativeEye[3]{0,160,-200};
    const float candidates[][3]{{100,160,-200},{-100,160,-200},{0,270,-170}};
    float output[3]{7,8,9};const float untouched[3]{7,8,9};
    const auto run=[&](TraversalObserver::Orbit& orbit,OrbitWorld& world,unsigned frame,unsigned tick,
                       unsigned preset=0,unsigned movement=1,std::uint32_t reference=3){
        return orbit.Apply(1,2,reference,preset,movement,frame,tick,focus,nativeEye,candidates,3,100,OrbitWorld::Probe,&world,output);
    };
    {
        TraversalObserver::Orbit orbit;OrbitWorld world;
        // Only travel to the preferred eye crosses this thin wall. Its sight
        // ray and endpoint volume both clear, so omitting travel would fail.
        world.walls.push_back({{45,155,-205},{55,165,-195}});
        assert(!OrbitWorld::Probe(candidates[0],focus,&world).hit);
        assert(run(orbit,world,1,100)&&orbit.selected==1&&output[0]==-100);
        orbit.Reset();world.walls={{{106,145,-215},{110,175,-185}}};
        // Both central rays clear, but the final eye's +X volume enters wall.
        assert(!OrbitWorld::Probe(nativeEye,candidates[0],&world).hit);
        assert(!OrbitWorld::Probe(candidates[0],focus,&world).hit);
        assert(run(orbit,world,2,101)&&orbit.selected==1);
        orbit.Reset();world.walls={{{35,120,-90},{45,128,-70}}};
        assert(!OrbitWorld::Probe(nativeEye,candidates[0],&world).hit);
        assert(run(orbit,world,3,102)&&orbit.selected==1); // Sight is blocked separately.
        orbit.Reset();world.walls={{{-10,90,-10},{10,110,10}}};
        assert(run(orbit,world,4,103)&&orbit.selected==0); // Sight ends 35cm before the wall-bound actor focus.
        orbit.Reset();world.walls={{{80,140,-220},{120,180,-180}},{{-120,140,-220},{-80,180,-180}}};
        assert(run(orbit,world,5,104)&&orbit.selected==2&&output[1]==270); // Both sides fail; an overhead slot clears.
    }
    {
        TraversalObserver::Orbit orbit;OrbitWorld world;
        world.walls={{{-1000,-1000,15},{1000,1000,1000}}};
        const float closeNative[3]{0,156,14},chest[3]{0,125,0},points[][3]{{65,185,-160}};
        assert(!OrbitWorld::Probe(closeNative,points[0],&world).hit);
        float parallel[3];std::memcpy(parallel,points[0],sizeof(parallel));
        assert(!ObserverCollision::Limit(closeNative,parallel,100,[&](const float* a,const float* b){return OrbitWorld::Probe(a,b,&world);}));
        // The real native center is free beside this plane, although an
        // artificial start offset enters the wall. Check travel centrally and
        // eye volume only at its destination, rather than offsetting the origin.
        assert(orbit.Apply(1,2,3,0,1,1,100,chest,closeNative,points,1,100,OrbitWorld::Probe,&world,output));
        assert(output[0]==65&&output[2]==-160);
    }
    {
        TraversalObserver::Orbit orbit;OrbitWorld world;
        world.walls={{{80,140,-220},{120,180,-180}}};
        assert(run(orbit,world,1,100)&&orbit.selected==1);world.walls.clear();
        for(unsigned frame=2;frame<=121;++frame){
            const auto before=world.calls;
            assert(run(orbit,world,frame,100+frame*11)&&orbit.selected==1&&output[0]==-100);
            assert(world.calls==before+8); // Re-probe this slot each generation, never rotate back to preferred.
        }
        world.walls={{{-120,140,-220},{-80,180,-180}}};
        assert(run(orbit,world,122,1600)&&orbit.selected==0); // A new wall invalidates the retained slot immediately.
        world.walls.clear();const auto before=world.calls;
        float movedFocus[3]{20,100,0},movedCandidates[3][3];std::memcpy(movedCandidates,candidates,sizeof(candidates));movedCandidates[0][0]+=20;
        assert(orbit.Apply(1,2,3,0,1,122,1601,movedFocus,nativeEye,movedCandidates,3,100,OrbitWorld::Probe,&world,output));
        assert(world.calls==before&&output[0]==100); // A second eye uses the first complete result, even if inputs were rebuilt.
        assert(orbit.Apply(1,2,3,0,1,123,1602,movedFocus,nativeEye,movedCandidates,3,100,OrbitWorld::Probe,&world,output));
        assert(world.calls==before+8&&output[0]==120); // Moving actor coordinates get fresh clearance next generation.
    }
    {
        TraversalObserver::Orbit orbit;OrbitWorld world;
        for(unsigned key=0;key<5;++key){
            orbit.Reset();world.walls={{{80,140,-220},{120,180,-180}}};
            assert(run(orbit,world,1,100)&&orbit.selected==1);world.walls.clear();
            const auto who=key==0?10:1,scene=key==1?20:2,reference=key==2?30:3,preset=key==3?1:0,movement=key==4?2:1;
            assert(orbit.Apply(who,scene,reference,preset,movement,1,101,focus,nativeEye,candidates,3,100,OrbitWorld::Probe,&world,output));
            assert(orbit.selected==0&&output[0]==100); // Player/scene/reference/preset/movement reset even within the same generation.
        }
    }
    {
        TraversalObserver::Orbit orbit;OrbitWorld world;world.blocked=true;world.fraction=.5f;
        std::memcpy(output,untouched,sizeof(output));
        assert(!run(orbit,world,1,100)&&orbit.selected==-1&&!std::memcmp(output,untouched,sizeof(output)));
        const auto failed=world.calls;assert(failed==3);
        world.blocked=false;
        assert(!run(orbit,world,1,101)&&world.calls==failed); // Failed render results are cached too.
        assert(!run(orbit,world,2,219)&&world.calls==failed); // All-fail scans are limited to 120ms.
        assert(run(orbit,world,3,220)&&world.calls==failed+8&&orbit.selected==0);
        orbit.Reset();world.blocked=true;world.fraction=.5f;
        assert(!run(orbit,world,1,100));const auto initial=world.calls;
        const float shifted[3]{11,100,0};
        assert(!orbit.Apply(1,2,3,0,1,2,101,shifted,nativeEye,candidates,3,100,OrbitWorld::Probe,&world,output));
        assert(world.calls==initial+3); // Moving focus over 10cm bypasses failure throttling immediately.
        assert(!orbit.Apply(1,2,3,0,1,3,220,shifted,nativeEye,candidates,3,100,OrbitWorld::Probe,&world,output));
        assert(world.calls==initial+3);
        assert(!orbit.Apply(1,2,3,0,1,4,221,shifted,nativeEye,candidates,3,100,OrbitWorld::Probe,&world,output));
        assert(world.calls==initial+6);
        assert(!run(orbit,world,4,221,1)&&world.calls==initial+9); // A changed preset bypasses throttle and same-frame refusal.
    }
    {
        TraversalObserver::Orbit orbit;OrbitWorld world;
        const float nan=std::numeric_limits<float>::quiet_NaN();
        float badFocus[3]{nan,100,0},badEye[3]{0,nan,0},badCandidate[][3]{{0,100,nan}},tooClose[][3]{{0,100,-44}};
        const auto invalid=[&](const float* target,const float* eye,const float (*points)[3],float units,TraversalObserver::Orbit::Probe probe){
            orbit.Reset();std::memcpy(output,untouched,sizeof(output));
            assert(!orbit.Apply(1,2,3,0,1,1,100,target,eye,points,1,units,probe,&world,output));
            assert(!std::memcmp(output,untouched,sizeof(output)));
        };
        invalid(badFocus,nativeEye,candidates,100,OrbitWorld::Probe);invalid(focus,badEye,candidates,100,OrbitWorld::Probe);
        invalid(focus,nativeEye,badCandidate,100,OrbitWorld::Probe);invalid(focus,nativeEye,tooClose,100,OrbitWorld::Probe);
        invalid(focus,nativeEye,candidates,-100,OrbitWorld::Probe);invalid(focus,nativeEye,candidates,0,OrbitWorld::Probe);
        invalid(focus,nativeEye,candidates,nan,OrbitWorld::Probe);invalid(focus,nativeEye,candidates,100,nullptr);
        world.invalid=true;invalid(focus,nativeEye,candidates,100,OrbitWorld::Probe);world.invalid=false;
        world.blocked=true;world.fraction=nan;invalid(focus,nativeEye,candidates,100,OrbitWorld::Probe);
        world.fraction=.999f;orbit.Reset();assert(run(orbit,world,1,100)); // A collision at the endpoint is permitted.
        world.blocked=false;
        for(unsigned alias=0;alias<3;++alias){
            orbit.Reset();float aFocus[3],aNative[3],aCandidates[3][3];
            std::memcpy(aFocus,focus,sizeof(aFocus));std::memcpy(aNative,nativeEye,sizeof(aNative));std::memcpy(aCandidates,candidates,sizeof(aCandidates));
            float* aliased=alias==0?aFocus:alias==1?aNative:aCandidates[1];
            assert(orbit.Apply(1,2,3,0,1,1,100,aFocus,aNative,aCandidates,3,100,OrbitWorld::Probe,&world,aliased));
            assert(!std::memcmp(aliased,candidates[0],sizeof(output))); // Output can alias any input: write only after every query.
        }
        orbit.Reset();float overlap[3][3];std::memcpy(overlap,candidates,sizeof(overlap));
        assert(orbit.Apply(1,2,3,0,1,1,100,focus,nativeEye,overlap,3,100,OrbitWorld::Probe,&world,overlap[0]+1));
        assert(!std::memcmp(overlap[0]+1,candidates[0],sizeof(output))); // Partial input/output overlap is safe too.
        orbit.Reset();const auto calls=world.calls;
        assert(orbit.Apply(1,2,3,0,1,1,100,focus,candidates[0],candidates,3,100,OrbitWorld::Probe,&world,output));
        assert(world.calls==calls+7); // Native eye already at candidate: skip the sub-centimeter travel segment.
    }
}
}

int main(){
    OrbitChecks();
    using Movement=NativeTraversalMovement::Kind;
    using View=ScriptedCamera::View;
    assert(TraversalView::CanPair(View::None,false));
    assert(!TraversalView::CanPair(View::FirstPerson,false));
    assert(TraversalView::CanPair(View::FirstPerson,true));
    assert(!TraversalView::CanPair(View::Scene,true));
    assert(!TraversalView::CanPair(View::NativeAction,false)); // Retain sequential eyes for the native lift shot.
    assert(!TraversalView::CanPair(View::FirstPerson,true,true)); // Attachment transitions keep one native draw per update.
    assert(!TraversalView::CanPair(View::None,false,true)); // No replay during animation release.
    {
        const float root[]{4000,-230,-4500},stale[]{-5400,170,-4200},authored[]{5,160,7};
        float view[12]{0,0,1,0,1,0,1,0,0,-1400,150,-8700};
        assert(TraversalObserver::ActionEye(root,stale,100,view)&&view[9]==root[0]&&view[11]>root[2]);
        assert(TraversalObserver::ActionEye(root,authored,100,view)&&view[9]==root[0]+5);
    }
    {
        TraversalObserver::AnimatedEyeFollow eye;
        float root[]{100,-230,-4500},car[]{100,-400,-4500},view[12]{0,0,1,0,1,0,1,0,0,0,0,0};
        const float lower[]{0,140,0},higher[]{0,210,0};
        assert(eye.Apply(1,car,root,lower,100,100,view));
        root[1]+=100;car[1]+=100;
        assert(eye.Apply(1,car,root,higher,100,118,view));
        const float before=view[10];
        assert(before>root[1]+153&&before<root[1]+164);
        root[1]-=40;car[1]-=40;
        assert(eye.Apply(1,car,root,nullptr,100,120,view)&&std::fabs(view[10]-before+40)<.001f);
        root[1]+=50;
        assert(eye.Apply(1,car,root,higher,100,136,view)&&view[10]<before-15); // Local root jump is filtered.
        assert(eye.Apply(2,car,root,lower,100,138,view)&&view[10]==root[1]+143.5f); // Another carrier starts fresh.
    }
    {
        TraversalObserver::HatchExit exit;
        const float root[]{0,0,0},eye[]{45,75,0},nextRoot[]{2,12,0};
        exit.Remember(1,2,100,root,eye);
        assert(!exit.Available(1,9,116)&&exit.Available(1,2,116)&&!exit.Available(1,2,285));
        float bridged[]{47,87,0};
        assert(exit.Apply(nextRoot,100,116,bridged)&&bridged[0]==47&&bridged[1]==87);
        const float movingRoot[]{2,25,0};
        float moved[]{2,176,0};
        assert(exit.Apply(movingRoot,100,236,moved)&&moved[0]==24.5f&&moved[1]==138);
        assert(!exit.Available(1,2,356));
    }
    {
        TraversalObserver::LiftStereoView pair;
        ElevatorTransport::Carrier car{7,90,{20,80,40}};
        float left[]{0,0,1,0,1,0,1,0,0,10,236,20};
        assert(!pair.Apply({12,0,true},1,2,3,100,car,100,left));
        car.position[1]+=18;
        float right[]{1,0,0,0,1,0,0,0,-1,60,250,90};
        assert(!pair.Apply({12,1,true},1,4,3,120,car,100,right)&&right[9]==60);
        assert(pair.Apply({12,1,true},1,2,3,120,car,100,right));
        assert(!std::memcmp(left,right,9*sizeof(float))&&right[9]==10&&right[10]==254&&right[11]==20);
        car.object=95;
        assert(!pair.Apply({12,1,true},1,2,3,120,car,100,right));
        assert(!pair.Apply({13,1,true},1,2,3,120,car,100,right));
    }
    {
        TraversalObserver::RoofEye eye;
        float car[]{100,-410,-4900},root[]{110,-10,-4900},hatch[]{40,-11,-4900};
        float actor[]{0,0,1,0,1,0,1,0,0},view[12]{};
        const HeadPose head{{{1,0,0},{0,1,0},{0,0,1}}, {},0,10,true};
        assert(eye.Apply(1,2,3,4,5,car,6,hatch,actor,root,head,100,100,view));
        assert(view[1]<-.95f&&view[0]<0&&view[9]==76&&view[10]==51&&view[11]==-4900);
        const float roof=(hatch[1]-view[10])/view[1];
        assert(std::fabs(view[9]+roof*view[0]-hatch[0])<18&&std::fabs(view[11]+roof*view[2]-hatch[2])<.001f);
        float facing[9];std::memcpy(facing,view,sizeof(facing));
        car[1]+=160;hatch[1]+=160;root[0]+=50;root[1]-=30;actor[2]=-1;actor[6]=-1;
        assert(eye.Apply(1,2,3,4,5,car,6,hatch,actor,root,head,100,116,view));
        assert(!std::memcmp(view,facing,sizeof(facing))&&view[9]==76&&view[10]==211&&view[11]==-4900);
        assert(eye.RecentlyApplied(1,2,400)&&!eye.RecentlyApplied(1,3,400)&&!eye.RecentlyApplied(1,2,470));
        const HeadPose lookLeft{{{.8660254f,0,.5f},{0,1,0},{-.5f,0,.8660254f}}, {},0,11,true};
        assert(eye.Apply(1,2,3,4,5,car,6,hatch,actor,root,lookLeft,100,117,view)&&std::fabs(view[2])>.1f);
        root[1]+=1000;
        assert(!eye.Apply(1,2,3,4,6,car,6,hatch,actor,root,head,100,120,view));
    }
    {
        TraversalObserver::RoofEye roof;
        const HeadPose head{{{1,0,0},{0,1,0},{0,0,1}}, {},0,1,true};
        const float previous[]{0,0,1,0,1,0,1,0,0,110,145,-4900};
        float view[12]{},hatch[]{40,0,-4900},root[]{110,0,-4900};
        assert(roof.Apply(1,2,3,4,5,hatch,5,hatch,previous,root,head,100,100,view,previous));
        for(unsigned a=0;a<12;++a)assert(std::fabs(view[a]-previous[a])<.001f);
        hatch[1]+=30;root[1]+=30;
        assert(roof.Apply(1,2,3,4,5,hatch,5,hatch,previous,root,head,100,200,view));
        assert(view[1]<-.3f&&view[1]>-.85f&&view[10]>92&&view[10]<175);
        TraversalObserver::HatchExit exit;
        exit.Remember(1,2,200,root,view+9,view);
        float standing[12];std::memcpy(standing,previous,sizeof(standing));
        assert(exit.Apply(root,100,200,standing+9,standing)&&std::fabs(standing[1]-view[1])<.001f);
    }
    for(unsigned phase=0;phase<=9;++phase)
        assert(NativeTraversalMovement::AnimatedCameraSample(Movement::Pipe,phase)==(phase>=1&&phase<=4));
    for(auto kind:{Movement::Ledge,Movement::WallHug,Movement::Ladder,Movement::Hatch})
        assert(!NativeTraversalMovement::AnimatedCameraSample(kind,0));
    assert(NativeTraversalMovement::AnimatedCameraSample(Movement::Balcony,0));
    {
        const float authored[3]{0,170,0};
        const float target[12]{0,0,1,0,1,0,1,0,0,0,170,100};
        float view[12];
        std::memcpy(view,target,sizeof(view));
        OrbitWorld world;
        const auto probe=[&](const float* a,const float* b){return OrbitWorld::Probe(a,b,&world);};
        assert(!TraversalObserver::ClearBalconyEye(authored,100,view,probe));
        assert(world.calls==5&&!std::memcmp(view,target,sizeof(view)));
        world.walls.push_back({{4,165,50},{8,175,70}});
        assert(TraversalObserver::ClearBalconyEye(authored,100,view,probe));
        assert(std::fabs(view[11]-43.f)<.001f&&!std::memcmp(view,target,9*sizeof(float)));
        world.invalid=true;
        assert(TraversalObserver::ClearBalconyEye(authored,100,view,probe));
        assert(!std::memcmp(view+9,authored,sizeof(authored)));

        TraversalObserver::CheckedActionEye checked;
        checked.Begin(1,2,3,Movement::PickLock);
        world.invalid=false;std::memcpy(view,target,sizeof(view));
        assert(checked.Clip(authored,100,100,view,probe)&&std::fabs(view[11]-43.f)<.001f);
        world.invalid=true;std::memcpy(view,target,sizeof(view));
        assert(checked.Clip(authored,100,140,view,probe)&&std::fabs(view[11]-43.f)<.001f);
        assert(checked.Clip(authored,100,221,view,probe)&&view[11]==authored[2]);
        checked.Begin(1,4,3,Movement::PickLock);std::memcpy(view,target,sizeof(view));
        assert(checked.Clip(authored,100,222,view,probe)&&view[11]==authored[2]);
    }
    for(auto kind:{Movement::Ledge,Movement::WallHug,Movement::Pipe,Movement::Ladder}){
        assert(NativeTraversalMovement::Control(Movement::None,kind,false)==kind);
        assert(NativeTraversalMovement::Control(Movement::None,kind,true)==Movement::None);
        assert(NativeTraversalMovement::Control(kind,Movement::None,true)==kind);
    }
    assert(NativeTraversalMovement::Control(Movement::None,Movement::Window,false)==Movement::None);
    for(auto kind:{Movement::Ledge,Movement::WallHug})assert(TraversalView::FirstPerson(kind,true));
    {
        TraversalControls::NativeAxes axes;
        const float tangent[]{0,0,1},bodyRight[]{0,0,1},reverse[]{0,0,-1};
        const float right[]{1,0},left[]{-1,0},down[]{0,-1},neutral[2]{};
        const float downRight[]{.5f,-.5f},up[]{0,1};
        assert(axes.Direction(Movement::Ledge,right,tangent,bodyRight)==8);
        assert(axes.Direction(Movement::Ledge,left,tangent,bodyRight)==16);
        assert(axes.Direction(Movement::Ledge,neutral,tangent,bodyRight)==0);
        assert(axes.Direction(Movement::Ledge,right,tangent,reverse)==16);
        assert(axes.Direction(Movement::Ledge,down,tangent,bodyRight)==5);
        assert(axes.Direction(Movement::Ledge,up,tangent,bodyRight)==1);
        assert(axes.Direction(Movement::Ledge,downRight,tangent,bodyRight)==8);
        assert(axes.Direction(Movement::WallHug,downRight,tangent,bodyRight)==16);
        assert(axes.Direction(Movement::WallHug,left,tangent,bodyRight)==8);
        assert(axes.Direction(Movement::Ledge,left,tangent,bodyRight,1)==16);
        assert(axes.Direction(Movement::WallHug,right,tangent,bodyRight,1)==16);
        constexpr float radiansPerDegree=.01745329252f;
        for(int degrees=-45;degrees<=45;++degrees){
            for(const float radius:{.35f,.65f,1.f}){
                const float angle=static_cast<float>(degrees)*radiansPerDegree;
                const float x=radius*std::cos(angle),y=radius*std::sin(angle);
                float rightSector[]{x,y},leftSector[]{-x,y};
                assert(axes.Direction(Movement::Ledge,rightSector,tangent,bodyRight,1)==13);
                assert(axes.Direction(Movement::Ledge,leftSector,tangent,bodyRight,-1)==21);
                TraversalControls::SnapStick(rightSector);TraversalControls::SnapStick(leftSector);
                assert(rightSector[0]==1&&rightSector[1]==0&&leftSector[0]==-1&&leftSector[1]==0);
            }
        }
    }
    {
        TraversalControls::PipeArrival arrival{1,123,456,TraversalControls::SideBits(Movement::WallHug,false)};
        assert(arrival.Filter(8,false,false)==0); // Native movement changed before the VR input worker caught up.
        assert(arrival.Filter(0,true,false)==0&&arrival.towardPipe==8); // Actor is still turning.
        assert(arrival.Filter(8,true,false)==0&&arrival.towardPipe==8);
        assert(arrival.Filter(16,true,false)==16&&arrival.towardPipe==0);
        assert(arrival.Filter(8,true,false)==8);
        arrival={1,456,123,TraversalControls::SideBits(Movement::WallHug,true)};
        assert(arrival.Filter(0,true,true)==0&&arrival.towardPipe==0);
        assert(arrival.Filter(16,true,false)==16); // Deliberate return after a neutral sample.
        const float tangent[]{0,0,1},otherHeading[]{.6f,-.8f,0},idle[3]{};
        float aligned[3]{};
        assert(TraversalControls::WallHugHeading(16,tangent,otherHeading,aligned));
        assert(std::fabs(aligned[2]-1.f)<.001f&&aligned[0]==0&&aligned[1]==0);
        assert(TraversalControls::WallHugHeading(8,tangent,idle,aligned)&&aligned[2]==-1);
        assert(!TraversalControls::WallHugHeading(5,tangent,otherHeading,aligned));
    }
    {
        constexpr std::uintptr_t exe=0x400000,slot=0x9B1124,guide=0x1001000,table=0x789A8C;
        unsigned type=1;
        float tangent[]{0.f,0.f,-1.f};
        const auto read=[&](std::uintptr_t address,auto& out){
            const auto copy=[&](const auto& value){
                if constexpr(sizeof(value)==sizeof(out)){
                    std::memcpy(&out,&value,sizeof(out));return true;
                }
                return false;
            };
            if(address==slot)return copy(guide);
            if(address==guide)return copy(table);
            if(address==guide+0x88)return copy(type);
            return address==guide+0x28&&copy(tangent);
        };
        for(auto kind:{Movement::WallHug,Movement::Ledge}){
            type=kind==Movement::WallHug?1u:0u;
            for(float orientation:{-1.f,1.f})for(float nativeFacing:{-1.f,1.f})for(float facing:{-1.f,1.f}){
                const float native[]{nativeFacing*.65f,.75f},observer[]{facing,0.f};
                tangent[2]=orientation;
                float axis[3]{},yaw=0;
                assert(NativeTraversalMovement::ReadLateralAxis(exe,slot,kind,read,axis));
                assert(axis[2]==orientation&&TraversalObserver::GuideMovementYaw(axis,native,observer,yaw));
                TraversalControls::Axes axes;
                for(float direction:{-1.f,1.f}){
                    float stick[]{direction,.85f};
                    axes.Apply(1,2,3,kind,true,yaw,stick);
                    assert(stick[0]==direction*nativeFacing*facing&&stick[1]==.85f);
                }
                const float endOn[]{0.f,1.f};
                assert(TraversalObserver::GuideMovementYaw(axis,native,endOn,yaw));
                float stick[]{1.f,-.85f};
                axes.Apply(1,2,3,kind,true,yaw,stick);
                assert(stick[0]==nativeFacing*facing&&stick[1]==-.85f);
            }
        }
        float axis[3]{};
        assert(!NativeTraversalMovement::ReadLateralAxis(exe,slot,Movement::WallHug,read,axis)); // wrong active guide
        assert(!NativeTraversalMovement::ReadLateralAxis(exe,slot,Movement::Fence,read,axis));
        assert(!NativeTraversalMovement::ReadLateralAxis(exe,0,Movement::Ledge,read,axis));
    }
    {
        const NativeTraversalMovement::PipeGuide guide{1,{1,0,0},{100,20,30},{100,420,30}};
        float eye[]{105.f,260.f,33.f};
        assert(TraversalObserver::ClearPipeEye(guide,6,100,eye));
        assert(eye[0]==128&&eye[1]==260&&eye[2]==33);
        assert(!TraversalObserver::ClearPipeEye(guide,6,100,eye));
        eye[0]=105;eye[1]=442;
        assert(!TraversalObserver::ClearPipeEye(guide,6,100,eye));
        assert(!TraversalObserver::ClearPipeEye(guide,3,100,eye));
    }
    for(auto kind:{Movement::ClimbOnto,Movement::PullUp})assert(TraversalView::FirstPerson(kind,true));
    for(auto kind:{Movement::None,Movement::Pipe,Movement::Ladder,Movement::Window})
        assert(!TraversalView::FirstPerson(kind,true));
    assert(!TraversalView::FirstPerson(Movement::Ledge,false));
    for(unsigned phase=0;phase<=10;++phase)
        assert(TraversalView::FirstPerson(Movement::Pipe,true,phase)==(phase>=1&&phase<=4));
    for(auto kind:{Movement::Pipe,Movement::Ladder,Movement::Obstacle,Movement::Window,Movement::Balcony})
        assert(TraversalView::FirstPerson(kind,true,0,true));
    TraversalView::RenderedBody body;
    body.Publish(1,2,3,true,.01f);assert(body.Visible(1,2,3)); // Short clip's first observer frame.
    body.Publish(1,2,3,true,.7f);assert(body.Visible(1,2,3)); // Native movement ends while the view lease remains.
    body.Publish(1,2,3,true,.1f);assert(body.Visible(1,2,3)); // Preserve the last animation frames through fade-out.
    assert(!body.Visible(1,2,4)&&!body.Visible(2,2,3)&&!body.Visible(1,4,3));
    body.Publish(1,2,3,true,0);assert(!body.Visible(1,2,3));
    body.Publish(1,2,3,false,1);assert(!body.Visible(1,2,3)); // First-person ledge and other actions never borrow this view.
    body.Publish(1,2,3,false,0,true);assert(body.Hide(1)&&!body.Hide(2)); // Console third-person flags cannot reveal the hero in a rendered eye view.
    {
        const std::uintptr_t player=0x1000,modifier=0x3000;
        std::map<std::uintptr_t,std::uint32_t> memory{{player+0x328,12},{player+0x32c,1},{player+0x330,32},
            {player+0x84,modifier},{modifier+0x14,1},{modifier+0x18,12},{modifier+0x1c,32}};
        auto read=[&](std::uintptr_t at,auto& output){
            for(unsigned i=0;i<sizeof(output);i+=4){
                const auto found=memory.find(at+i);if(found==memory.end())return false;
                std::memcpy(reinterpret_cast<unsigned char*>(&output)+i,&found->second,4);
            }
            return true;
        };
        assert(TraversalView::LeftClimbingAttachment(player,Movement::Ladder,read));
        assert(TraversalView::LeftClimbingAttachment(player,Movement::Pipe,read));
        assert(!TraversalView::LeftClimbingAttachment(player,Movement::Hatch,read));
        memory[modifier+0x18]=13;
        assert(!TraversalView::LeftClimbingAttachment(player,Movement::Ladder,read));
        body.Publish(1,2,3,false,0,true,true);assert(body.climbingArms&&body.Hide(1));
        body.Publish(1,2,3,false,0,true);assert(!body.climbingArms&&body.Hide(1));
    }
    {
        TraversalObserver::FirstPersonEye ledge;
        HeadPose head{};head.valid=true;head.tick=1;
        TrackingReference::Yaw(3.14159265f,&head.r[0][0]);
        const float actor[9]{0,0,1,0,1,0,1,0,0};
        float view[12]{0,0,1,0,1,0,1,0,0,100,156,200},r[3][3]{};
        assert(ledge.Apply(1,2,3,Movement::Ledge,head,actor,view,r));
        assert(view[2]==-1&&view[6]==-1&&r[0][0]==1); // Eye faces with actor, regardless of HMD direction at entry.
        assert(view[9]==100&&view[10]==156&&view[11]==200); // Keep the stable eye height / carrier translation.
        const float animatedActor[9]{.1f,0,.994987f,0,1,0,.994987f,0,-.1f};
        assert(ledge.Apply(1,2,3,Movement::Ledge,head,animatedActor,view,r)&&view[2]==-1&&view[6]==-1); // Native torso yaw cannot shake the entry frame.
        TrackingReference::Yaw(3.14159265f+1.4f,&head.r[0][0]);
        assert(ledge.Apply(1,2,3,Movement::Ledge,head,actor,view,r));
        assert(std::fabs(std::atan2(r[0][2],r[2][2])-1.29f)<.001f&&TraversalObserver::Rotation(r));
        float original[12];std::memcpy(original,view,sizeof(view));head.valid=false;
        assert(!ledge.Apply(1,2,3,Movement::Ledge,head,actor,view,r)&&!std::memcmp(view,original,sizeof(view)));
        head.valid=true;assert(ledge.Apply(1,2,4,Movement::Ledge,head,actor,view,r)&&r[0][0]==1); // Recenter has a new entry look.
        TrackingReference::Yaw(3.14159265f+1.4f,&head.r[0][0]);
        assert(ledge.Apply(1,2,4,Movement::WallHug,head,actor,view,r)&&view[2]==-1&&view[6]==-1&&r[0][0]==1);
        // The same player/reference can move directly from hanging to a
        // back-to-wall ledge, without an ordinary camera frame between them.
        const float entered=3.14159265f+1.4f;
        TrackingReference::Yaw(entered,&head.r[0][0]);
        for(auto kind:{Movement::ClimbOnto,Movement::PullUp,Movement::Pipe}){
            assert(ledge.Apply(1,2,4,kind,head,actor,view,r)&&view[2]==-1&&r[0][0]==1);
            TrackingReference::Yaw(entered+2.1f,&head.r[0][0]);
            assert(ledge.Apply(1,2,4,kind,head,actor,view,r));
            assert(std::fabs(std::atan2(r[0][2],r[2][2])-1.4f)<.001f);
            TrackingReference::Yaw(entered,&head.r[0][0]);
        }
    }
    {
        // HugWall turns the world root after entry. An approach facing the
        // wall must not remain latched once the native actor turns his back.
        constexpr float pi=3.14159265359f;
        for(float worldYaw:{0.f,.7f,pi,-1.8f}){
            TraversalObserver::FirstPersonEye ledge;
            HeadPose head{};head.valid=true;head.tick=1;
            TrackingReference::Yaw(pi,&head.r[0][0]); // Physical look on entry is independent of the actor.
            float view[12]{0,0,1,0,1,0,1,0,0,100,156,200},look[3][3]{};
            for(float turn:{0.f,.25f,.5f,.75f,1.f}){
                const float angle=worldYaw+turn*pi,s=std::sin(angle),c=std::cos(angle);
                const float root[9]{s,0,c,0,1,0,c,0,-s};
                assert(ledge.Apply(1,2,3,Movement::WallHug,head,root,view,look));
                for(unsigned a=0;a<9;++a)
                    assert(std::fabs(view[a]-(a<3||a>=6?-root[a]:root[a]))<.001f);
                assert(view[9]==100&&view[10]==156&&view[11]==200); // No position/height mutation.
            }
            TrackingReference::Yaw(pi+.5f,&head.r[0][0]);
            const float angle=worldYaw+pi,s=std::sin(angle),c=std::cos(angle);
            const float root[9]{s,0,c,0,1,0,c,0,-s};float nativeFrame[9]{};
            assert(ledge.Apply(1,2,3,Movement::WallHug,head,root,view,look));
            assert(std::fabs(std::atan2(look[0][2],look[2][2])-.5f)<.001f); // Root turning must not recenter HMD look.
            assert(TraversalObserver::MovementFrame(root,nativeFrame));
            float yaw=0;assert(ObserverMovementYaw(nativeFrame,view,yaw));
            assert(std::fabs(yaw)<.001f); // The settled eye and native input both face outward.
            for(float direction:{-1.f,1.f}){
                TraversalControls::Axes axes;float stick[]{direction,.7f};
                axes.Apply(1,2,3,Movement::WallHug,true,yaw,stick);
                assert(stick[0]==direction&&stick[1]==.7f);
                float visible[9];std::memcpy(visible,view,sizeof(visible));ApplyHeadRotation(visible,look);
                // A/D follows the outward ledge: -/+ of the composed root's reversed right.
                // Verify displacement against the visible right, not merely
                // that two copies of a generated camera frame are identical.
                float screenRight=0;for(unsigned a=0;a<3;++a)screenRight-=stick[0]*root[6+a]*visible[6+a];
                assert(screenRight*direction>.8f);
            }
        }
    }
    {
        TraversalObserver::FirstPersonEye eye;
        HeadPose head{};head.valid=true;head.tick=100;
        TrackingReference::Yaw(0,&head.r[0][0]);
        float view[12]{0,0,1,0,1,0,1,0,0,100,156,200},look[3][3]{};
        const float actor[]{0.f,0.f,-1.f,0.f,1.f,0.f,-1.f,0.f,0.f};
        assert(eye.Apply(1,2,3,Movement::Pipe,head,actor,view,look,100)&&view[2]==1);
        TrackingReference::Yaw(.35f,&head.r[0][0]);
        const float acrossWindow[]{1.f,0.f,0.f};
        assert(eye.Apply(1,2,3,Movement::Window,head,actor,view,look,120,acrossWindow));
        assert(view[0]>.1f&&view[2]>.9f&&std::fabs(std::atan2(look[0][2],look[2][2])-.35f)<.001f);
        for(std::uint32_t t=140;t<=400;t+=20)
            assert(eye.Apply(1,2,3,Movement::Window,head,actor,view,look,t,acrossWindow));
        assert(view[0]>.999f&&std::fabs(view[2])<.001f);
        const float root[]{100.f,200.f,300.f},offset[]{10.f,70.f,-30.f};
        assert(TraversalObserver::AnimatedEye(root,offset,100.f,view));
        assert(std::fabs(view[9]-113.5f)<.001f&&view[10]==273.5f&&view[11]==270.f);
        const float implausible[]{500.f,0.f,0.f};
        assert(!TraversalObserver::AnimatedEye(root,implausible,100.f,view)&&view[10]==273.5f);
    }
    const TraversalObserver::ReferenceHandoff handoffWait{1,2,3,UINT32_MAX-50};
    assert(handoffWait.Hold(1,2,3,0,false));
    assert(!handoffWait.Hold(1,2,3,0,true)); // Fresh pose completes the handoff immediately.
    assert(!handoffWait.Hold(1,2,3,151,false)); // A missing publisher cannot freeze gameplay indefinitely.
    assert(!handoffWait.Hold(2,2,3,0,false)&&!handoffWait.Hold(1,4,3,0,false));
    assert(!handoffWait.Hold(1,2,4,0,false)); // F7/new reference is independent.
    {
        const auto pose=[](float yaw){
            HeadPose out{};out.valid=true;out.tick=1;
            out.r[0][0]=out.r[2][2]=std::cos(yaw);out.r[0][2]=std::sin(yaw);
            out.r[2][0]=-std::sin(yaw);out.r[1][1]=1;return out;
        };
        constexpr float pi=3.14159265359f;
        TraversalObserver::EntryLook look;
        auto head=pose(pi);float rotation[3][3];std::memcpy(rotation,head.r,sizeof(rotation));
        assert(look.Apply(1,2,3,true,head,1,rotation));
        assert(std::fabs(rotation[0][0]-1)<.001f); // Looking backwards on entry cannot reverse the orbit.
        head=pose(pi+pi/6);std::memcpy(rotation,head.r,sizeof(rotation));
        assert(look.Apply(1,2,3,true,head,1,rotation));
        assert(std::fabs(rotation[0][0]-std::cos(pi/6))<.001f); // Later free look remains relative to entry.
        std::memcpy(rotation,head.r,sizeof(rotation));
        assert(look.Apply(1,2,3,true,head,.5f,rotation)&&TraversalObserver::Rotation(rotation));
        float saved[3][3];std::memcpy(saved,rotation,sizeof(saved));
        assert(!look.Apply(1,2,3,false,head,1,rotation)&&!look.ready);
        assert(!std::memcmp(saved,rotation,sizeof(saved))); // Dressing/dialogue/jump do not change their look frame.
        std::memcpy(rotation,head.r,sizeof(rotation));
        assert(look.Apply(1,2,3,true,head,1,rotation)&&std::fabs(rotation[0][0]-1)<.001f);
        for(unsigned key=0;key<3;++key){
            head=pose(.3f*float(key+1));std::memcpy(rotation,head.r,sizeof(rotation));
            assert(look.Apply(10+key,20+key,30+key,true,head,1,rotation));
            assert(std::fabs(rotation[0][0]-1)<.001f); // Player, scene and recenter own separate entry frames.
        }
        head.valid=false;std::memcpy(saved,rotation,sizeof(saved));
        assert(!look.Apply(12,22,32,true,head,1,rotation)&&!std::memcmp(saved,rotation,sizeof(saved)));
    }
    {
        const float target[3]{0,100,0},oldEye[3]{0,100,-100},newEye[3]{-100,100,0};
        float view[9]{0,0,1,0,1,0,1,0,0};
        assert(TraversalObserver::Retarget(target,oldEye,newEye,view));
        assert(std::fabs(view[0]-1)<.001f&&std::fabs(view[2])<.001f); // New eye still frames the actor.
        HeadPose zero{},head{};zero.valid=head.valid=true;zero.tick=head.tick=1;
        for(unsigned a=0;a<3;++a)zero.r[a][a]=1;
        const float yaw=.4f;head.r[0][0]=head.r[2][2]=std::cos(yaw);
        head.r[0][2]=std::sin(yaw);head.r[2][0]=-std::sin(yaw);head.r[1][1]=1;
        float r[3][3];RelativeRotation(zero,head,r);
        const float forward[9]{0,0,1,0,1,0,1,0,0};float tracked[9];std::memcpy(tracked,forward,sizeof(tracked));
        ApplyHeadRotation(tracked,r);const float angle=std::atan2(tracked[0],tracked[2]);
        assert(TraversalObserver::Retarget(target,oldEye,newEye,tracked));
        assert(std::fabs(std::remainder(std::atan2(tracked[0],tracked[2])-1.57079632679f-angle,6.28318530718f))<.001f);
        // A shoulder fallback preserves free look; it does not force head orientation to the target.
        const float nearEye[3]{0,100,-25};std::memcpy(tracked,forward,sizeof(tracked));
        assert(TraversalObserver::Retarget(target,oldEye,nearEye,tracked)&&!std::memcmp(tracked,forward,sizeof(tracked)));
        const float leanedEye[3]{15,105,-100},fallback[3]{-100,140,-20};
        std::memcpy(tracked,forward,sizeof(tracked));ApplyHeadRotation(tracked,r);
        float original[9];std::memcpy(original,tracked,sizeof(original));
        assert(TraversalObserver::Retarget(target,leanedEye,fallback,tracked));
        assert(TraversalObserver::Retarget(target,fallback,leanedEye,tracked));
        for(unsigned a=0;a<9;++a)assert(std::fabs(tracked[a]-original[a])<.001f); // Lean parallax and pitch/roll survive a round trip.
        float saved[9];std::memcpy(saved,tracked,sizeof(saved));
        assert(!TraversalObserver::Retarget(target,target,newEye,tracked)&&!std::memcmp(saved,tracked,sizeof(saved)));
        const float vertical[3]{0,0,0};
        assert(!TraversalObserver::Retarget(target,vertical,newEye,tracked)&&!std::memcmp(saved,tracked,sizeof(saved)));
    }
    {
        // A pipe/wall-hug actor stands in front of a wall at Z=15cm.
        // Focus's look-at point is deliberately 30cm ahead of the root and
        // can sit inside the wall; it is not a safe collision-ray origin.
        const float lookTarget[3]{0,105,30},chestOrigin[3]{0,125,0};
        float eye[3]{0,185,-160};
        const auto query=[](const float* target,float* candidate,float units,void*){
            return ObserverCollision::Limit(target,candidate,units,[](const float* start,const float* end){
                const float a=start[2]-15,b=end[2]-15;
                if(a*b>0)return ObserverCollision::Hit{true,false,1};
                if(std::fabs(end[2]-start[2])<.001f)return ObserverCollision::Hit{true,false,1};
                return ObserverCollision::Hit{true,true,(15-start[2])/(end[2]-start[2])};
            });
        };
        TraversalObserver::SafeEye safe;
        assert(!safe.Apply(1,2,3,lookTarget,eye,100,query,nullptr));
        assert(safe.Apply(1,2,3,chestOrigin,eye,100,query,nullptr)&&eye[2]==-160);
        // Retarget still uses lookTarget; clearance and framing have distinct purposes.
        const float before[3]{0,185,-160};float basis[9]{0,0,1,0,1,0,1,0,0};
        assert(TraversalObserver::Retarget(lookTarget,before,eye,basis)&&basis[2]>.999f);
    }
    {
        // A pipe pose can keep all nine clearance rays inside the wall for
        // many frames. Its current native camera must keep updating in VR.
        TraversalObserver::SafeEye safe;const float target[3]{0,125,0};
        const auto blocked=[](const float*,float*,float,void*){return false;};
        const float nativeBasis[9]{0,0,1,0,1,0,1,0,0};
        float look[3][3]{{1,0,0},{0,1,0},{0,0,1}};
        for(unsigned n=0;n<120;++n){
            float view[12]{},controls[9]{},nativeEye[3]{-50,170+float(n),-100};
            float preset[3]{100,180,-160};
            assert(!safe.Apply(1,2,3,target,preset,100,blocked,nullptr,nativeEye));
            const float yaw=.005f*n;look[0][0]=look[2][2]=std::cos(yaw);
            look[0][2]=std::sin(yaw);look[2][0]=-std::sin(yaw);
            assert(TraversalObserver::NativeView(nativeBasis,nativeEye,look,view,controls));
            assert(!std::memcmp(view+9,nativeEye,sizeof(nativeEye))); // Follow the current native camera, never its old frame.
            assert(!std::memcmp(controls,nativeBasis,sizeof(controls))); // Authored movement uses the displayed observer frame.
            assert(std::fabs(view[0]+std::sin(yaw))<.001f&&std::fabs(view[2]-std::cos(yaw))<.001f);
        }
        float view[12]{},controls[9]{},invalid[9]{};
        const float nativeEye[3]{-50,170,-100};
        assert(!TraversalObserver::NativeView(invalid,nativeEye,look,view,controls));
        float corruptEye[3]{0,std::numeric_limits<float>::quiet_NaN(),0};
        assert(!TraversalObserver::NativeView(nativeBasis,corruptEye,look,view,controls));
    }
    {
        struct Queries {unsigned calls=0;int mode=0;float lastTarget=0;} queries;
        const auto query=[](const float* target,float* eye,float,void* user){
            auto& q=*static_cast<Queries*>(user);++q.calls;q.lastTarget=target[0];
            if(q.mode==0)return false;
            if(q.mode==2&&eye[0]>0)return false;
            if(q.mode==3){eye[0]=std::numeric_limits<float>::quiet_NaN();return true;}
            if(q.mode==4){eye[2]=target[2]+2*(eye[2]-target[2]);return true;}
            if(q.mode==5)for(unsigned a=0;a<3;++a)eye[a]=target[a]+(eye[a]-target[a])*.5f;
            if(q.mode==6||q.mode==7){
                float distance=0;for(unsigned a=0;a<3;++a)distance+=(eye[a]-target[a])*(eye[a]-target[a]);
                const float fraction=20/std::sqrt(distance);
                if(q.mode==7||eye[0]>0)for(unsigned a=0;a<3;++a)eye[a]=target[a]+(eye[a]-target[a])*fraction;
            }
            return true;
        };
        TraversalObserver::SafeEye safe;float target[3]{0,110,0},eye[3]{100,180,-160};
        const float original[3]{100,180,-160},mirror[3]{-100,180,-160},native[3]{-50,170,-100};
        assert(!safe.Apply(1,2,3,target,eye,100,query,&queries)&&!safe.ready);
        assert(!std::memcmp(eye,original,sizeof(eye))); // First failure cannot authorize an unchecked camera.
        queries.mode=1;assert(safe.Apply(1,2,3,target,eye,100,query,&queries));
        queries.mode=0;std::memcpy(eye,original,sizeof(eye));const auto calls=queries.calls;
        assert(!safe.Apply(1,2,3,target,eye,100,query,&queries)&&queries.calls==calls+2);
        // Even the previous eye is revalidated; a newly closed door cannot retain stale clearance.
        queries.mode=2;assert(safe.Apply(1,2,3,target,eye,100,query,&queries,native,mirror)&&eye[0]==-100);
        queries.mode=6;std::memcpy(eye,original,sizeof(eye));
        assert(safe.Apply(1,2,3,target,eye,100,query,&queries,native,mirror)&&eye[0]==-100);
        queries.mode=7;std::memcpy(eye,original,sizeof(eye));
        assert(safe.Apply(1,2,3,target,eye,100,query,&queries));
        float shortDistance=0;for(unsigned a=0;a<3;++a)shortDistance+=(eye[a]-target[a])*(eye[a]-target[a]);
        assert(std::fabs(std::sqrt(shortDistance)-20)<.001f); // A proven short eye is usable if no farther candidate clears.
        queries.mode=0;target[0]=20;std::memcpy(eye,original,sizeof(eye));
        assert(!safe.Apply(1,2,3,target,eye,100,query,&queries)&&queries.lastTarget==20);
        queries.mode=5;assert(safe.Apply(1,2,3,target,eye,100,query,&queries)&&eye[0]==60&&eye[2]==-80);
        queries.mode=3;assert(!safe.Apply(1,2,3,target,eye,100,query,&queries)); // Corrupt native result.
        queries.mode=4;assert(!safe.Apply(1,2,3,target,eye,100,query,&queries)); // Query cannot move beyond the requested ray.
        queries.mode=0;assert(!safe.Apply(1,2,4,target,eye,100,query,&queries)&&!safe.ready);
        // A new calibration/scene/actor cannot borrow a previously safe world point.
    }
    std::map<std::uintptr_t,unsigned char> memory;
    const auto put=[&](std::uintptr_t at,const auto& value){
        const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i)memory[at+i]=bytes[i];
    };
    const auto read=[&](std::uintptr_t at,auto& value){
        auto* bytes=reinterpret_cast<unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i){
            const auto found=memory.find(at+i);if(found==memory.end())return false;bytes[i]=found->second;
        }return true;
    };
    constexpr std::uintptr_t exe=0x400000,data=0x1000000,player=0x2000000,controller=0x3000000,
        camera=0x4000000,strategy=0x5000000,scene=0x6000000,manager=0x7000000,action=0x8000000;
    put(player+0xB50,controller);put(controller,GameAddress::At(exe,0x38D99C));
    put(controller+0x21,static_cast<unsigned char>(5));put(controller+0xC4,static_cast<unsigned char>(1));
    put(data+0x6978,camera);put(controller+0x24,camera);put(camera+0x2C,std::uint32_t(0x04000000));
    put(controller+0x98,strategy);for(unsigned slot:{0xA0u,0xA4u,0xA8u,0xB0u})put(controller+slot,strategy);
    put(player+0xFF5,static_cast<unsigned char>(0));put(player+0x88,static_cast<unsigned char>(0));
    put(player+0x104D,static_cast<unsigned char>(0));put(player+0x17C,std::uintptr_t(0));
    const auto mode=[&](int value){put(controller+0xD0,value);};
    const auto native=[&]{return TraversalView::Inspect(exe,data,player,read);};
    TraversalView::Lease lease;
    const auto view=[&](std::uint32_t now,std::uint32_t zero=10,bool hold=false){
        return lease.Update(player,scene,zero,now,native(),hold,TraversalView::Excluded(exe,data,player,read));
    };
    {
        using NativeTraversalMovement::CameraAction;
        constexpr std::uintptr_t victim=0xA000000,npcManager=0xA100000,npcAction=0xA200000,hatch=0xA300000;
        constexpr std::uintptr_t table=0x797460,nameQuery=0x640940;
        constexpr std::uint32_t name=0x797498;
        unsigned char query[]{0xB8,0,0,0,0,0xC3};
        std::memcpy(query+1,&name,sizeof(name));
        const char type[]="ZHM3ActorStrangleInElevator";
        put(action+0x14,victim);put(action+0x18,hatch);
        put(victim+0x17C,npcManager);put(npcManager+4,std::uintptr_t(0));
        put(npcAction,table);put(npcAction+4,0x2000000Cu);put(npcAction+8,victim);
        put(npcAction+0xA4,hatch);put(table+0x20,nameQuery);put(nameQuery,query);put(name,type);
        NativeElevatorAction::Lease shaft;
        const auto update=[&](unsigned now,CameraAction kind=CameraAction::None){
            return shaft.Update(exe,player,scene,now,kind,action,read);
        };
        assert(update(100,CameraAction::ElevatorStrangle).hatch==hatch);
        assert(update(150).victim==victim); // The action manager's empty handoff.
        put(npcManager+4,npcAction);
        assert(update(1900).hatch==hatch); // The real NPC stage outlasts any camera grace.
        put(npcAction+0xA4,hatch+1);
        assert(!update(2050)); // A different hatch does not inherit the camera.
        put(npcAction+0xA4,hatch);put(player+0x1378,victim);put(player+0x137C,static_cast<unsigned char>(1));
        assert(update(2100).hatch==hatch); // Late camera attachment on the elevator roof.
        put(npcAction+8,victim+1);
        assert(!update(2300)); // Non-owning native action is rejected.
        put(npcAction+8,victim);
        assert(update(2500).hatch==hatch);
        NativeElevatorAction::VictimPose victimPose;
        constexpr std::uintptr_t model=0x7200000,npcRoot=0x7201000;
        put(victim+4,npcRoot);put(npcRoot+0x60,victim);put(victim+0x6C,model);
        put(npcAction+0x14,0u);
        assert(!victimPose.Update(exe,player,scene,{victim,hatch},2510,read)); // Leave Garotte_01 intact.
        put(npcAction+0x14,1u);
        assert(victimPose.Update(exe,player,scene,{victim,hatch},2530,read)==model);
        assert(victimPose.Sample(model)==(std::uint64_t(2530)<<32|model));
        using LiftPose=NativeElevatorAction::VictimPose;
        assert(LiftPose::ArmWeight(LiftPose::ReleaseDelay)==0);
        assert(LiftPose::ArmWeight(LiftPose::ReleaseDelay+LiftPose::LoweringTime/2)==.5f);
        assert(LiftPose::ArmWeight(LiftPose::ReleaseDelay+LiftPose::LoweringTime)==1.f);
        put(npcAction+0x14,2u);
        assert(victimPose.Update(exe,player,scene,{victim,hatch},2590,read)==model);
        assert(victimPose.pullStarted==2530); // Physics inherits the same relaxation clock.
        assert(victimPose.Update(exe,player,scene,{},2810,read)==model);
        put(npcRoot+0x60,victim+1);
        assert(!victimPose.Update(exe,player,scene,{},2900,read));
        assert(!update(2501,CameraAction::RailDisposal));
        put(player+0x137C,static_cast<unsigned char>(0));
        assert(!shaft.Update(exe,player,scene+1,2502,CameraAction::None,0,read));
    }
    {
        using namespace NativeTraversalMovement;
        mode(7);put(player+0x17C,manager);put(manager+4,action);put(action+0x0C,player);
        put(player+0x88,static_cast<unsigned char>(1));
        put(action,GameAddress::At(exe,0x392604));put(action+4,0x10000014u);
        assert(ReadCameraAction(exe,player,read)==CameraAction::Hatch);
        const auto setup=GameAddress::At(exe,0x20A732),finishSetup=GameAddress::At(exe,0x20A78E);
        put(setup,0x3C28468Au);put(setup+4,0x3C5A7E02u);put(setup+8,0x8A5674FFu);put(setup+12,0xC0842946u);
        put(finishSetup,0xFF2846C6u);assert(VerifiedHatchClipLayout(exe,read));
        put(action+0x28,std::uint16_t(2));assert(!HatchClipActive(action,read));
        put(action+0x28,std::uint16_t(0xFF));assert(HatchClipActive(action,read));
        put(action+0x28,std::uint16_t(0x102));assert(!HatchClipActive(action,read));
        put(action+0x28,std::uint16_t(0x103));assert(HatchClipActive(action,read));
        put(action+0x28,std::uint16_t(0x1FF));assert(HatchClipActive(action,read));
        put(action+0x28,std::uint16_t(0x2FF));assert(!HatchClipActive(action,read));
        put(finishSetup,0xFF2846CCu);assert(!VerifiedHatchClipLayout(exe,read));
        assert(native().direct==player&&native().movement==Movement::Hatch);
        assert(TraversalView::FirstPerson(Movement::Hatch,true,0,true)&&view(1)==player);
        put(action+0x0C,player+1);assert(ReadCameraAction(exe,player,read)==CameraAction::None);
        put(action+0x0C,player);put(action,GameAddress::At(exe,0x3922DC));put(action+4,0x10000009u);
        put(action+0x1C,4u);assert(native().movement==Movement::RailDisposal&&native().direct==player);
        put(action+0x1C,7u);assert(native().movement==Movement::None); // Container, not a railing.
        put(action,GameAddress::At(exe,0x392E9C));put(action+4,0x10000032u);
        std::uintptr_t owned=0;
        assert(ReadCameraAction(exe,player,read,&owned)==CameraAction::ElevatorStrangle&&owned==action&&native().movement==Movement::None);
        put(action,GameAddress::At(exe,0x3922DC));
        assert(ReadCameraAction(exe,player,read,&owned)==CameraAction::None&&!owned);
        assert(!ScriptedCamera::HideThirdPersonBody(View::NativeAction,true,true));
        put(player+0x17C,std::uintptr_t(0));put(player+0x88,static_cast<unsigned char>(0));lease.Reset();
    }
    // Recorded in the Steam mission: low obstacles use movement12 while
    // mode2/toggle1/action0 stay identical to ordinary walking throughout.
    constexpr std::uintptr_t movement=0x9000000;
    put(player,GameAddress::At(exe,0x390E8C));put(player+0x654,movement);
    put(player+0x5D0+12*4,movement);mode(2);put(player+0x104D,static_cast<unsigned char>(1));
    assert(native().movement==Movement::ClimbOnto&&native().direct==player&&view(10)==player);
    assert(view(11)==player); // No missing entry frame and no 180ms wait to recognize ownership.
    put(player+0x88,static_cast<unsigned char>(1));mode(7);lease.Reset();
    assert(view(11)==player&&lease.movement==Movement::ClimbOnto);
    assert(TraversalView::Select(view(11),View::Scene)==View::FirstPerson); // The native entry shot may set cinematic.
    put(player+0x88,static_cast<unsigned char>(0));mode(2);
    put(player+0x5D0+12*4,std::uintptr_t(0));put(player+0x5D0+15*4,movement);
    assert(native().movement==Movement::PullUp&&view(12)==player); // Pipe/ledge finishing transition retains the view.
    put(player+0x654,std::uintptr_t(0));put(player+0x5D0+15*4,std::uintptr_t(0));lease.Reset();
    put(player+0x654,movement);put(player+0x5D0+10*4,movement);put(movement+0x38,player);put(movement+0x44,10u);
    put(movement+0x4F4,12u);mode(7);put(controller+0x21,static_cast<unsigned char>(4));
    assert(native().movement==Movement::Fence&&native().pipePhase==12&&view(14)==player);
    assert(NativeTraversalMovement::AnimatedCameraSample(Movement::Fence,9));
    assert(TraversalView::FirstPerson(Movement::Fence,false,12,true));
    put(controller+0x21,static_cast<unsigned char>(5));put(movement+0x4F4,7u);
    assert(view(15)==player&&lease.movement==Movement::Fence&&!NativeTraversalMovement::AnimatedCameraSample(Movement::Fence,7));
    put(movement+0x4F4,0u);assert(native().movement==Movement::Ledge);
    constexpr std::uintptr_t groundMovement=0xC000000;
    put(player+0x5D0+3*4,groundMovement);put(player+0x654,groundMovement);
    put(groundMovement+0x38,player);put(groundMovement+0x44,3u);put(movement+0x4F4,9u);
    mode(2);assert(native().movement==Movement::None);
    mode(1);lease.Reset();assert(native().movement==Movement::Fence&&view(16)==player);
    put(groundMovement+0x38,player+1);assert(native().movement==Movement::None);
    put(player+0x5D0+3*4,std::uintptr_t(0));
    put(player+0x654,std::uintptr_t(0));put(player+0x5D0+10*4,std::uintptr_t(0));lease.Reset();
    put(player+0x104D,static_cast<unsigned char>(0));
    put(player+0x654,movement);put(player+0x5D0+18*4,movement);put(movement+0x38,player);mode(1);
    for(unsigned phase=1;phase<=9;++phase){
        put(movement+0x4EC,phase);
        assert(NativeTraversalMovement::PipePhase(player,Movement::Pipe,read)==phase);
        assert(view(20+phase)==player&&lease.movement==Movement::Pipe&&lease.pipePhase==phase);
    }
    put(movement+0x38,player+1);assert(!NativeTraversalMovement::PipePhase(player,Movement::Pipe,read));
    put(movement+0x38,player);put(movement+0x4EC,10u);assert(!NativeTraversalMovement::PipePhase(player,Movement::Pipe,read));
    assert(!NativeTraversalMovement::PipePhase(player,Movement::Ladder,read));
    put(movement+0x4EC,4u);assert(view(40)==player&&lease.pipePhase==4);
    put(movement+0x4EC,0u);assert(view(41)==player&&lease.pipePhase==4); // Preserve the exit eye until native ordinary view returns.
    put(player+0x654,std::uintptr_t(0));put(player+0x5D0+18*4,std::uintptr_t(0));lease.Reset();
    mode(7);assert(native().valid&&native().positional&&!view(100)); // No speculative mode7 capture.
    assert(TraversalView::Select(0,ScriptedCamera::Inspect(exe,data,player,read))==ScriptedCamera::View::Scene);
    mode(1);assert(native().direct==player&&view(200)==player);
    ActionViewControls::Button preset;
    assert(preset.Tick(view(205)!=0,true,false).consume);
    mode(7);const auto handoff=view(210);assert(handoff==player);
    assert(TraversalView::Select(handoff,ScriptedCamera::Inspect(exe,data,player,read))==ScriptedCamera::View::FirstPerson);
    const auto change=preset.Tick(handoff!=0,false,true);
    assert(change.consume&&change.next); // Mode7 retains preset routing and bypasses Scene's native-eye cache reset.
    mode(2);put(player+0x104D,static_cast<unsigned char>(1));
    assert(native().ordinary&&view(250)==player&&view(400)==player);
    mode(7);assert(view(410)==player); // A short native FPS pulse cannot finish the lease.
    mode(2);assert(view(500)==player&&view(749)==player&&!view(750));
    mode(7);assert(!view(760)); // Finished traversal cannot authorize a later unrelated scene.
    mode(1);put(player+0x104D,static_cast<unsigned char>(0));assert(view(1000)==player);
    mode(7);assert(view(6000)==player&&!view(6001)); // Bounded positional handoff.
    mode(1);assert(view(7000)==player);mode(7);
    assert(!view(7100,10,true)&&!view(15000,10,true)); // Menus suspend rendering without consuming the lease.
    assert(view(15010)==player&&!view(15020,11)); // Recenter invalidates immediately.
    mode(1);assert(view(16000,11)==player);mode(7);
    assert(!lease.Update(player,scene+1,11,16010,native())); // New scene cannot inherit a traversal.
    mode(1);assert(view(17000,11)==player);mode(7);
    assert(!lease.Update(player+1,scene,11,17010,native())); // Nor a replacement actor.
    mode(1);assert(view(18000)==player);mode(7);put(controller+0x24,camera+1);
    assert(!native().valid&&!view(18010));put(controller+0x24,camera);
    mode(1);assert(view(19000)==player);mode(7);put(controller+0xB0,strategy+1);
    assert(!native().valid&&native().handoff&&view(19010)==player&&!view(19101));put(controller+0xB0,strategy);
    mode(1);assert(view(20000)==player);mode(7);put(controller+0xC4,static_cast<unsigned char>(0));
    assert(!native().valid&&!view(20010));put(controller+0xC4,static_cast<unsigned char>(1));
    mode(1);assert(view(21000)==player);mode(7);put(controller+0x21,static_cast<unsigned char>(4));
    assert(!native().valid&&!view(21010));put(controller+0x21,static_cast<unsigned char>(5));
    mode(1);assert(view(22000)==player);mode(7);put(camera+0x2C,std::uint32_t(0x04000001));
    assert(!native().valid&&!view(22010));put(camera+0x2C,std::uint32_t(0x04000000));
    std::uint32_t time=23000;
    for(std::uint32_t id:{0x1000001Au,0x10000044u,0x10000009u}){
        mode(1);put(player+0x17C,std::uintptr_t(0));assert(view(time)==player);mode(7);
        put(player+0x17C,manager);put(manager+4,action);put(action+4,id);
        assert(!native().positional&&!view(time+10));time+=100; // Rifle assembly/disposal/other actions stay native scenes.
    }
    put(player+0x17C,std::uintptr_t(0));
    mode(1);assert(view(25000)==player);mode(7);put(player+0x88,static_cast<unsigned char>(1));
    assert(!native().positional&&!view(25010));put(player+0x88,static_cast<unsigned char>(0));
    constexpr std::uintptr_t dialog=0x9000000,system=0xA000000,renderer=0xB000000;
    mode(1);assert(view(26000)==player);mode(7);
    put(data+0x69A8,dialog);put(dialog,GameAddress::At(exe,0x397ACC));put(dialog+0x54,std::uint32_t(1));
    put(dialog+0x30,player);put(dialog+0x34,player+1);
    assert(TraversalView::Excluded(exe,data,player,read)&&!view(26010)); // Real dialogue wins even after traversal.
    put(dialog+0x54,std::uint32_t(0));mode(1);assert(view(27000)==player);mode(7);
    put(GameAddress::At(exe,0x420820),system);put(system+0x97C,renderer);
    put(renderer,GameAddress::At(exe,0x3638EC));put(renderer+0x300,std::int32_t(1));
    assert(TraversalView::Excluded(exe,data,player,read)&&!view(27010)); // Opera/native cutsequence wins.
    put(renderer+0x300,std::int32_t(0));mode(1);assert(view(28000)==player);
    assert(!lease.Update(player,scene,10,28010,native(),false,true)); // Movie/ragdoll/Requiem/disabled feature gate.
    // The real shield entry puts the native controller into mode1 with
    // +FF5 set and +104D clear. Those also look like an ordinary traversal
    // lock. Recognize the exact queued action, then the held victim once
    // the action queue empties, without carrying over a preceding observer.
    constexpr std::uint32_t victim=0xC000000,victimTable=0xD000000;
    mode(1);assert(view(29000)==player);
    put(player+0xFF5,static_cast<unsigned char>(1));
    put(player+0x17C,manager);put(manager+4,action);
    put(action,static_cast<std::uint32_t>(GameAddress::At(exe,0x3923E0)));
    put(action+4,NativeHostageAction::Grab);
    put(action+8,victim);put(action+0x10,static_cast<std::uint32_t>(player));
    assert(TraversalView::Excluded(exe,data,player,read)&&!view(29010)&&!lease.owner);
    put(manager+4,std::uintptr_t(0));put(player+0x1050,victim);
    put(victim,victimTable);put(victimTable+0x120,static_cast<std::uint32_t>(GameAddress::At(exe,0xE7770)));
    put(victim+0x9D9,static_cast<unsigned char>(4));
    assert(TraversalView::Excluded(exe,data,player,read)&&!view(29020));
    put(victim+0x9D9,static_cast<unsigned char>(0));
    assert(!TraversalView::Excluded(exe,data,player,read)&&view(29030)==player); // Stale victim pointer alone has no authority.
    put(player+0x1050,std::uint32_t(0));put(manager+4,action);
    put(action,static_cast<std::uint32_t>(GameAddress::At(exe,0x392438)));
    put(action+4,NativeHostageAction::Release);
    put(action+0x0C,static_cast<std::uint32_t>(player));put(action+0x10,victim);
    assert(TraversalView::Excluded(exe,data,player,read)&&!view(29040));
    std::puts("Traversal observer lease: mode1/7 handoff, FPS pulses/end, pauses, camera ownership and shield entry/hold/release exclusion PASS");
}
