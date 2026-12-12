#include "finisher_view.hpp"
#include "action_view_controls.hpp"
#include "gameplay_camera_fixture.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>
#include "observer_collision.hpp"
#include "observation_view.hpp"
bool Close(float a,float b){return std::fabs(a-b)<.001f;}
int main(){
    {
        using namespace ActionViewControls;
        Button button;
        assert(!button.Tick(false,false,false).consume);
        assert(button.Tick(true,true,false).consume);
        auto release=button.Tick(true,false,true);assert(release.consume&&release.next);
        button.Tick(true,true,false);release=button.Tick(false,false,true);
        assert(release.consume&&!release.next); // Action ended during press: no inventory tap leaks out.
        assert(!button.Tick(false,false,false).consume);
        FrameSelection pair;pair.Update(10,0,1);pair.Update(10,2,3);
        assert(pair.selected[0]==0&&pair.selected[1]==1); // Both eyes use one preset.
        pair.Update(11,2,3);assert(pair.selected[0]==2&&pair.selected[1]==3);
        const Offset defaults{.75f,.35f,.12f};
        assert(Preset(false,0,defaults).right==.35f&&Preset(false,1,defaults).right==-.35f);
        assert(Preset(false,2,defaults).right==0&&Preset(false,3,defaults).back==.8f);
        assert(Preset(true,3,{1.6f,1,.15f}).back==2.f&&Preset(true,3,{1.6f,1,.15f}).up==.65f);
    }
    {
        float left[4]{.8f,1.1f,.9f,1.2f},right[4]{1.1f,.8f,.9f,1.2f},offset[3]{-.032f,.01f,.02f};
        assert(ObservationView::CenterProjection(offset,left,right));
        assert(left[0]==left[1]&&left[2]==left[3]&&offset[0]==0&&offset[1]==0&&offset[2]==0);
        float otherOffset[3]{.032f,0,0};
        assert(ObservationView::CenterProjection(otherOffset,right,left));
        assert(!std::memcmp(left,right,sizeof(left))); // Both eyes use the same centred native view.
        float wide[4]{.8f,1.1f,.9f,1.2f};
        assert(ObservationView::CenterProjection(offset,wide,right,1.6f));
        assert(Close(wide[0],1.2f*1.6f)&&Close(wide[2],1.2f)); // Host centre crop preserves the intended FOV.
        float tall[4]{.8f,1.1f,.9f,1.2f};
        assert(ObservationView::CenterProjection(offset,tall,right,.7f));
        assert(Close(tall[0],1.1f)&&Close(tall[2],1.1f/.7f));
    }

    {
        ObservationView::Anchor fixed;HeadPose pose{};pose.valid=true;
        for(unsigned a=0;a<3;++a)pose.r[a][a]=1;
        float view[12]{0,0,1,0,1,0,1,0,0,10,170,20};
        assert(fixed.Apply(1,2,52,3,pose,view));
        pose.r[0][0]=pose.r[2][2]=0;pose.r[0][2]=1;pose.r[2][0]=-1;pose.p[0]=2;
        assert(fixed.Apply(1,2,52,3,pose,view));
        assert(Close(view[9],10)&&Close(view[10],170)&&Close(view[11],20));
        assert(Close(view[2],std::cos(.61f))); // Head yaw stops inside the closet.
        assert(fixed.Apply(1,2,52,4,pose,view)); // Recenter starts a new reference.
    }

    {
        float target[3]{0,110,0},eye[3]{0,180,-200};unsigned calls=0;
        const auto wall=[&](const float*,const float*){++calls;return ObserverCollision::Hit{true,true,.5f};};
        assert(ObserverCollision::Limit(target,eye,100,wall)&&calls==9&&eye[2]>-100&&eye[2]<-70);
        const float saved[3]{eye[0],eye[1],eye[2]};
        assert(!ObserverCollision::Limit(target,eye,100,[](const float*,const float*){return ObserverCollision::Hit{};}));
        assert(!std::memcmp(saved,eye,sizeof(saved)));
        const float identity[3][3]{{1,0,0},{0,1,0},{0,0,1}},away[3][3]{{-1,0,0},{0,1,0},{0,0,-1}};float rotation[3][3];
        FinisherView::TrackingRotation(away,identity,1,rotation);assert(Close(rotation[0][0],1)&&Close(rotation[2][2],1));
        FinisherView::TrackingRotation(away,identity,.5f,rotation);
        assert(Close(rotation[0][0]*rotation[0][0]+rotation[0][2]*rotation[0][2],1));
    }
    {
        // Native static-world hits carry no object REF. Their finite point
        // must shorten the observer ray just like a referenced object hit.
        const float start[3]{0,110,0},end[3]{0,110,-200},point[3]{0,110,-80};
        const auto wall=ObserverCollision::NativeSegment(true,.4f,point,start,end);
        assert(wall.valid&&wall.hit&&Close(wall.fraction,.4f));
        const auto clear=ObserverCollision::NativeSegment(false,1,point,start,end);
        assert(clear.valid&&!clear.hit);
        float invalid[3]{0,110,20};
        assert(!ObserverCollision::NativeSegment(true,.5f,invalid,start,end).valid);
        invalid[2]=std::numeric_limits<float>::quiet_NaN();
        assert(!ObserverCollision::NativeSegment(true,.5f,invalid,start,end).valid);
        assert(!ObserverCollision::NativeSegment(true,1.1f,point,start,end).valid);
        float staticEye[3]{0,110,-200};
        assert(ObserverCollision::Limit(start,staticEye,100,[&](const float*,const float*){return wall;}));
        assert(Close(staticEye[2],-65));
        struct Queries {unsigned calls=0;bool valid=true;float fraction=.2f;} queries;
        const auto query=[](const float* target,float* eye,float,void* user){
            auto& q=*static_cast<Queries*>(user);++q.calls;if(!q.valid)return false;
            for(unsigned a=0;a<3;++a)eye[a]=target[a]+(eye[a]-target[a])*q.fraction;
            return true;
        };
        ObserverCollision::Stable stable;const float target[3]{0,110,0};float eye[3]{0,180,-200};
        assert(stable.Apply(1,2,3,10,100,target,eye,100,query,&queries)&&Close(eye[2],-40));
        eye[2]=-200;queries.valid=false;
        assert(stable.Apply(1,2,3,10,101,target,eye,100,query,&queries)&&queries.calls==1&&Close(eye[2],-40));
        for(unsigned n=11;n<100;++n){
            float next[3]{0,180,-200};
            assert(stable.Apply(1,2,3,n,n*10,target,next,100,query,&queries)&&Close(next[2],-40));
        } // Query errors keep the observer offset instead of collapsing to FPS/restarting its blend.
        queries.valid=true;queries.fraction=1;float next[3]{0,180,-200};
        assert(stable.Apply(1,2,3,100,1000,target,next,100,query,&queries)&&next[2]<-40&&next[2]>-45);
        queries.fraction=.1f;next[2]=-200;
        assert(stable.Apply(1,2,3,101,1010,target,next,100,query,&queries)&&Close(next[2],-20)); // Shorten immediately.
        next[2]=-200;queries.fraction=1;
        assert(stable.Apply(1,2,4,102,1020,target,next,100,query,&queries)&&Close(next[2],-200)); // New reference clears the old clearance.
        float closeEye[3]{0,110,-100};
        assert(ObserverCollision::Limit(target,closeEye,100,[](const float*,const float*){return ObserverCollision::Hit{true,true,.4f};}));
        assert(Close(closeEye[2],-25)); // A close wall is a valid short observer, not a failed view.
    }
    assert(!FinisherView::HidePrimitive(0,false));
    assert(!FinisherView::HidePrimitive(1,true)&&!FinisherView::HidePrimitive(0x81,true));
    assert(FinisherView::HidePrimitive(0x80,true)&&FinisherView::HidePrimitive(0,true));
    FinisherView::Blend blend;
    assert(blend.Update(1,2,3,4,1,100)==0);
    for(unsigned frame=2;frame<=5;++frame){
        const auto now=100+50*(frame-1);
        const float a=blend.Update(1,2,3,4,frame,now);
        assert(Close(a,blend.Update(1,2,3,4,frame,now+10))); // Eyes/copies share displacement.
    }
    assert(blend.amount==1);
    const float heading[9]{0,0,1,0,1,0,1,0,0};float position[3]{10,170,20};
    assert(FinisherView::Offset(position,heading,100,1,.35f,.18f,.08f));
    assert(Close(position[0],28)&&Close(position[1],178)&&Close(position[2],-15));
    const float rotated[9]{1,0,0,0,1,0,0,0,-1};float turn[3]{};
    assert(FinisherView::Offset(turn,rotated,100,1,.35f,.18f,.08f));
    assert(Close(turn[0],-35)&&Close(turn[1],8)&&Close(turn[2],-18));
    for(unsigned frame=6;frame<=9;++frame)blend.Update(1,2,3,0,frame,100+50*(frame-1));
    assert(blend.amount==0&&blend.action==0); // Finish/cancel restores unshifted view.
    blend.Update(1,2,3,4,10,600);blend.Update(1,2,3,4,11,650);
    assert(blend.amount>0);assert(blend.Update(1,2,3,5,12,700)==0); // New action cannot inherit shown-body state.
    assert(blend.Update(1,2,3,5,13,1000)==0); // Menu/pause gap.
    blend.Update(1,2,3,5,14,1050);assert(blend.amount>0);
    assert(blend.Update(1,9,3,5,15,1100)==0); // Scene.
    blend.Update(1,9,3,5,16,1150);assert(blend.Update(1,9,8,5,17,1200)==0); // Recenter.
    assert(blend.Update(7,9,8,5,18,1250)==0);assert(blend.Update(0,9,8,5,19,1300)==0);
    const float bad[3]{std::numeric_limits<float>::quiet_NaN(),0,0};float saved[3];
    std::memcpy(saved,position,sizeof(saved));
    assert(!FinisherView::Offset(position,heading,100,1,.9f,0,0));
    assert(!FinisherView::Offset(position,heading,100,1,.35f,bad[0],0));
    assert(std::memcmp(saved,position,sizeof(saved))==0);
    {
        FinisherView::Focus focus;float view[12]{0,0,1,0,1,0,1,0,0,0,170,0};
        float actor[3]{};assert(focus.Apply(1,2,actor,100,1,1.6f,1,.15f,view));
        assert(Close(view[9],100)&&Close(view[10],185)&&Close(view[11],-160));
        float direction[3]{-100,105-185,30+160},dot=0,length=0;
        for(int a=0;a<3;++a){dot+=direction[a]*view[a];length+=direction[a]*direction[a];}
        assert(Close(dot/std::sqrt(length),1)); // Action centre projects straight ahead.
        assert(Close(view[7],0)&&view[4]>0); // No world roll.
        actor[0]=20;assert(focus.Apply(1,2,actor,100,1,1.6f,1,.15f,view));
        assert(Close(view[9],120)&&Close(view[11],-160)); // Actor translation, no orbit feedback.
        float before[12];std::memcpy(before,view,sizeof(view));
        assert(!focus.Apply(1,2,actor,100,1,4,1,0,view));assert(!std::memcmp(before,view,sizeof(view)));
        unsigned calls=0;
        const auto wall=[](const float*,float* eye,float,void* user){
            auto& count=*static_cast<unsigned*>(user);++count;
            if(count==1)return false;eye[2]*=.5f;return true;
        };
        assert(focus.Apply(1,2,actor,100,1,1.6f,1,.15f,view,nullptr,wall,&calls));
        assert(calls==2&&view[9]<actor[0]&&view[11]==-80); // Other shoulder, shortened before rendering.
        std::memcpy(before,view,sizeof(before));
        const auto blocked=[](const float*,float*,float,void*){return false;};
        assert(!focus.Apply(1,2,actor,100,1,1.6f,1,.15f,view,nullptr,blocked));
        assert(!std::memcmp(before,view,sizeof(before))); // Both blocked: retain the safe ordinary anchor.
    }
    unsigned char exe[1]{},data[0x6980]{},player[0x1100]{},manager[8]{},action[0xA0]{},camera[0x40]{};
    GameplayCameraFixture fixture;fixture.Init(exe,data,player,camera);
    GameplayCameraFixture::Put(camera,0x2C,std::uint32_t(0x04000000));
    const auto base=reinterpret_cast<std::uintptr_t>(exe),d=reinterpret_cast<std::uintptr_t>(data),p=reinterpret_cast<std::uintptr_t>(player);
    const auto read=[](std::uintptr_t address,auto& value){std::memcpy(&value,reinterpret_cast<void*>(address),sizeof(value));return true;};
    GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
    GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
    GameplayCameraFixture::Put(action,0,base+NativeMeleeAction::Tables[0]);GameplayCameraFixture::Put(action,0x0C,p);
    assert(NativeMeleeAction::Owned(base,p,reinterpret_cast<std::uintptr_t>(action),read));
    assert(!FinisherView::Action(base,d,p,read)); // Firearm-butt / ordinary hit keeps FPS.
    fixture.Mode(1);player[0x104D]=0;
    assert(!FinisherView::Traversal(base,d,p,read)); // Its temporary FPS-toggle lock is not climbing.
    fixture.Mode(2);player[0x104D]=1;
    for(unsigned i=1;i<sizeof(NativeMeleeAction::Tables)/sizeof(NativeMeleeAction::Tables[0]);++i){
        GameplayCameraFixture::Put(action,0,base+NativeMeleeAction::Tables[i]);
        for(unsigned stage:{0u,1u,3u,4u,6u}){
            GameplayCameraFixture::Put(action,0x50,stage);GameplayCameraFixture::Put(action,0x14,p+1);
            assert(!FinisherView::Action(base,d,p,read)&&NativeMeleeAction::Ordinary(base,p,reinterpret_cast<std::uintptr_t>(action),read));
        }
        GameplayCameraFixture::Put(action,0x50,5u);GameplayCameraFixture::Put(action,0x14,std::uintptr_t(0));
        assert(!FinisherView::Action(base,d,p,read));
        GameplayCameraFixture::Put(action,0x14,p+1);
        assert(FinisherView::Action(base,d,p,read)&&!FinisherView::Traversal(base,d,p,read));
        GameplayCameraFixture::Put(action,0x0C,p+1);assert(!FinisherView::Action(base,d,p,read));
        GameplayCameraFixture::Put(action,0x0C,p);
    }
    GameplayCameraFixture::Put(action,0,base+0x391964);GameplayCameraFixture::Put(action,0x0C,p);
    GameplayCameraFixture::Put(action,0x50,5u);GameplayCameraFixture::Put(action,0x14,p+1);
    assert(FinisherView::Action(base,d,p,read));player[0xFF5]=player[0x88]=1;
    assert(FinisherView::Action(base,d,p,read));assert(!GameplayCamera::ControlsAllowed(base,d,p,read));
    GameplayCameraFixture::Put(action,0,base+NativeMeleeAction::GarroteTable);GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000007));
    GameplayCameraFixture::Put(action,8,p);GameplayCameraFixture::Put(action,0x0C,p+1);
    player[0xFF5]=0;player[0x88]=1;
    assert(!GameplayCamera::NativeActionViewAllowed(base,d,p,read));
    assert(FinisherView::Action(base,d,p,read)); // Garrote victim is NOT the player.
    GameplayCameraFixture::Put(action,0x0C,p);
    GameplayCameraFixture::Put(action,0,base+NativeMeleeAction::SyringeTable);
    GameplayCameraFixture::Put(action,8,0u);GameplayCameraFixture::Put(action,0x10,p+1);assert(FinisherView::Action(base,d,p,read));
    GameplayCameraFixture::Put(action,8,1u);assert(!FinisherView::Action(base,d,p,read));
    GameplayCameraFixture::Put(action,8,0u);
    GameplayCameraFixture::Put(action,0x0C,p+1);assert(!FinisherView::Action(base,d,p,read));
    GameplayCameraFixture::Put(action,0,std::uintptr_t(0));GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000009));
    assert(!FinisherView::Action(base,d,p,read)); // Disposal remains hidden, not a finisher.
    player[0x88]=0;fixture.Mode(1);player[0x104D]=0;
    assert(FinisherView::Traversal(base,d,p,read)==p);player[0x104D]=1;
    assert(!FinisherView::Traversal(base,d,p,read));
    for(int mode:{4,5}){
        fixture.Mode(mode);GameplayCameraFixture::Put(fixture.controller,0xA8,reinterpret_cast<std::uintptr_t>(fixture.strategy));
        assert(FinisherView::Traversal(base,d,p,read)==p);
        fixture.controller[0x21]=4;assert(!FinisherView::Traversal(base,d,p,read));fixture.controller[0x21]=5;
    }
    fixture.Mode(2);
    fixture.Mode(4);player[0xFF5]=1;
    GameplayCameraFixture::Put(player,0x81C,base+0x390E5C);GameplayCameraFixture::Put(player,0x828,52u);
    GameplayCameraFixture::Put(player,0x82C,std::uintptr_t(123));
    assert(NativeCloset::Owns(base,d,p,read));assert(!FinisherView::Traversal(base,d,p,read));
    assert(GameplayCamera::ControlsAllowed(base,d,p,read));
    fixture.Mode(5);player[0xFF5]=0;player[0x104D]=1;
    assert(NativeCloset::Owns(base,d,p,read)&&GameplayCamera::ControlsAllowed(base,d,p,read));
    assert(!FinisherView::Traversal(base,d,p,read));
    GameplayCameraFixture::Put(player,0x828,51u);
    assert(NativeCloset::Observation(base,d,p,read)&&NativeCloset::ExitCommand(base,d,p,read)==51);
    assert(GameplayCamera::ControlsAllowed(base,d,p,read)&&!FinisherView::Traversal(base,d,p,read));
    GameplayCameraFixture::Put(player,0x828,25u);assert(!NativeCloset::Owns(base,d,p,read));
    fixture.Mode(2);player[0xFF5]=0;
    GameplayCameraFixture::Put(action,0,base+0x39275C);GameplayCameraFixture::Put(action,0x0C,p);
    assert(FinisherView::Traversal(base,d,p,read)==reinterpret_cast<std::uintptr_t>(action));
    GameplayCameraFixture::Put(action,0x0C,p+1);assert(!FinisherView::Traversal(base,d,p,read));
    std::puts("Finisher shoulder view: bounded offsets, stereo blend, restoration, scene/recenter, melee ownership and disposal exclusion PASS");
}
