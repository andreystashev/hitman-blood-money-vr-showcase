#include "scripted_camera.hpp"
#include "gameplay_camera_fixture.hpp"
#include "camera_anchor.hpp"
#include "gameplay_frame_policy.hpp"
#include <cassert>
#include <cstdio>
#include <map>

int main(){
    assert(ScriptedCamera::DialogFallback(true,false,false));
    assert(ScriptedCamera::DialogFallback(true,true,false));
    assert(!ScriptedCamera::DialogFallback(true,true,true)); // Working VR dialogue stays stereo.
    assert(!ScriptedCamera::DialogFallback(false,false,false)); // Missing gameplay view stays strict.

    {
        std::map<std::uintptr_t,unsigned char> memory;
        const auto put=[&](std::uintptr_t at,const auto& value){
            const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
            for(unsigned i=0;i<sizeof(value);++i)memory[at+i]=bytes[i];
        };
        const auto read=[&](std::uintptr_t at,auto& value){
            auto* bytes=reinterpret_cast<unsigned char*>(&value);
            for(unsigned i=0;i<sizeof(value);++i){
                const auto found=memory.find(at+i);if(found==memory.end())return false;
                bytes[i]=found->second;
            }return true;
        };
        constexpr std::uintptr_t exe=0x400000,system=0x1000000,renderer=0x2000000;
        const auto depth=[&]{return ScriptedCamera::CutsequenceDepth(exe,read);};
        assert(!depth());put(exe+0x420820,system);assert(!depth());
        put(system+0x97C,renderer);put(renderer,exe+0x3638EC);assert(!depth());
        put(renderer+0x300,std::int32_t(1));assert(depth()==1);
        const auto fallback=[&](int mode,bool observer,bool root,bool projection){
            return ScriptedCamera::CutsequenceFallback(depth(),mode,observer,root,projection);
        };
        // Recorded Opera state: mode1, no Bink or player dialogue, no main
        // projection. The completed native image must replace the frozen eye.
        assert(fallback(1,false,true,false));
        assert(GameplayFramePolicy::Choose(fallback(1,false,true,false),true,true,false,true)==GameplayFramePolicy::Output::Flat);
        assert(fallback(1,false,false,false));
        assert(!fallback(1,false,true,true)); // Complete VR view is preserved.
        for(int mode:{2,3,4,5,6,7,8,9})assert(!fallback(mode,false,false,false));
        assert(!fallback(1,true,false,false)); // Finisher/traversal observer owns it.
        put(renderer+0x300,std::int32_t(0));assert(!depth()&&!fallback(1,false,true,false));
        assert(GameplayFramePolicy::Choose(fallback(1,false,true,false),true,true,false,true)==GameplayFramePolicy::Output::Drop);
        assert(GameplayFramePolicy::Choose(fallback(2,false,true,true),true,true,true,true)==GameplayFramePolicy::Output::Stereo);
        for(std::int32_t value:{-1,17,0x7fffffff}){put(renderer+0x300,value);assert(!depth());}
        put(renderer+0x300,std::int32_t(2));assert(depth()==2);
        put(renderer,exe+0x3638F0);assert(!depth()); // Wrong renderer RTTI.
        put(renderer,exe+0x3638EC);memory.erase(renderer+0x300);assert(!depth());
        put(system+0x97C,std::uintptr_t(0));assert(!depth());
        put(exe+0x420820,std::uintptr_t(0));assert(!depth());
    }

    {float x=0,y=120,w=1920,h=840;assert(ScriptedCamera::FullscreenViewport(true,1920,1080,x,y,w,h)&&x==0&&y==0&&w==1920&&h==1080);
     x=0;y=120;w=512;h=256;assert(!ScriptedCamera::FullscreenViewport(true,1920,1080,x,y,w,h)&&w==512);
     w=1920;h=840;assert(!ScriptedCamera::FullscreenViewport(false,1920,1080,x,y,w,h)&&y==120);}

    {
        ScriptedCamera::SceneAnchor fixed;HeadPose entry{},moved{},zero{};
        entry.valid=true;entry.tick=100;entry.r[0][0]=entry.r[1][1]=entry.r[2][2]=1;
        entry.p[1]=1.55f;moved=entry;moved.tick=200;moved.p[0]=.2f;
        const float start[12]{0,0,1,0,1,0,1,0,0,20,160,30};float orbit[12]{},out[12]{};
        std::memcpy(orbit,start,sizeof(orbit));orbit[9]+=100;orbit[10]+=30;
        assert(fixed.Apply(1,2,3,entry,start,out,zero));
        assert(fixed.Apply(1,2,3,moved,orbit,out,zero));
        assert(!std::memcmp(out,start,sizeof(start))&&zero.tick==100&&zero.p[1]==1.55f);
        assert(fixed.Apply(1,8,3,moved,orbit,out,zero));
        assert(!std::memcmp(out,start,sizeof(start))&&zero.tick==100); // Same dialogue, another native shot camera.
        assert(fixed.Apply(1,2,4,moved,orbit,out,zero)&&zero.tick==200&&out[9]==orbit[9]);
        fixed.Reset();assert(fixed.Apply(1,2,4,moved,start,out,zero)&&out[9]==20);
        fixed.FollowCarrier(100,100,out);fixed.Apply(1,2,4,moved,start,out,zero);fixed.FollowCarrier(125,100,out);
        assert(out[10]==185&&out[9]==20); // Elevator transport preserves the stationary shot's relative height.
        fixed.Apply(1,2,4,moved,start,out,zero);fixed.FollowCarrier(125,100,out);assert(out[10]==185); // No accumulation.
        unsigned char renderer[0x2BB]{};std::uintptr_t identity=123;std::memcpy(renderer,&identity,sizeof(identity));
        renderer[0x2BA]=1;const auto who=reinterpret_cast<std::uintptr_t>(renderer);
        const auto read=[](std::uintptr_t at,auto& v){std::memcpy(&v,reinterpret_cast<void*>(at),sizeof(v));return true;};
        const auto write=[](std::uintptr_t at,const auto& v){std::memcpy(reinterpret_cast<void*>(at),&v,sizeof(v));return true;};
        ScriptedCamera::LetterboxLease letterbox;
        assert(letterbox.Begin(who,read,write)&&renderer[0x2BA]==0);
        assert(letterbox.Begin(who,read,write)&&letterbox.requested==1);
        assert(letterbox.Native(who+1,1)==1);
        assert(letterbox.End(read,write)&&renderer[0x2BA]==1);
        assert(letterbox.Begin(who,read,write));renderer[0x2BA]=letterbox.Native(who,0);
        assert(letterbox.End(read,write)&&renderer[0x2BA]==0); // Native exit wins.
        assert(letterbox.Begin(who,read,write));renderer[0x2BA]=letterbox.Native(who,1);
        assert(letterbox.End(read,write)&&renderer[0x2BA]==1);
        assert(letterbox.Begin(who,read,write));identity=456;std::memcpy(renderer,&identity,sizeof(identity));
        assert(!letterbox.End(read,write)&&renderer[0x2BA]==0); // Replaced renderer untouched.
    }
    unsigned char exe[1]{},data[0x69B0]{},player[0x1100]{},camera[0x40]{};
    GameplayCameraFixture f;f.Init(exe,data,player,camera);
    GameplayCameraFixture::Put(camera,0x2C,std::uint32_t(0x04000000));
    const auto base=reinterpret_cast<std::uintptr_t>(exe),d=reinterpret_cast<std::uintptr_t>(data),p=reinterpret_cast<std::uintptr_t>(player);
    const auto read=[](std::uintptr_t at,auto& value){std::memcpy(&value,reinterpret_cast<void*>(at),sizeof(value));return true;};
    {
        unsigned char event[0x6A8]{},dialog[0x6B4]{},eventRoot[0x54]{};
        const auto e=reinterpret_cast<std::uintptr_t>(event),dlog=reinterpret_cast<std::uintptr_t>(dialog);
        GameplayCameraFixture::Put(data,0x6974,e);GameplayCameraFixture::Put(event,0,base+0x38ED24);
        GameplayCameraFixture::Put(event,4,reinterpret_cast<std::uintptr_t>(eventRoot));
        GameplayCameraFixture::Put(event,0x2C,std::uint32_t(0x00480000));event[0x1BC]=1;
        const auto external=[&]{return ScriptedCamera::ExternalScene(base,d,p,read);};
        assert(!external().camera); // Idle event camera and unrelated ambient speech never take over.
        f.Mode(8);GameplayCameraFixture::Put(f.controller,0xB4,reinterpret_cast<std::uintptr_t>(f.strategy));
        assert(external().camera==e); // Concierge scene can yield the player camera before setting cinematic +88.
        f.Mode(5);GameplayCameraFixture::Put(f.controller,0xA8,reinterpret_cast<std::uintptr_t>(f.strategy));
        assert(!external().camera); // A forced traversal must not adopt an unrelated event camera.
        f.Mode(2);assert(!external().camera);
        player[0x88]=1;assert(external().camera==e&&external().root==reinterpret_cast<std::uintptr_t>(eventRoot));
        event[0x691]=1;assert(!external().camera);event[0x691]=0;
        event[0x1BC]=0;assert(!external().camera);event[0x1BC]=1;
        GameplayCameraFixture::Put(event,0x2C,std::uint32_t(0x00480001));assert(!external().camera);
        GameplayCameraFixture::Put(event,0x2C,std::uint32_t(0x00480000));
        GameplayCameraFixture::Put(event,0,base+0x38ED28);assert(!external().camera);
        GameplayCameraFixture::Put(event,0,base+0x38ED24);player[0x88]=0;
        GameplayCameraFixture::Put(data,0x69A8,dlog);GameplayCameraFixture::Put(dialog,0,base+0x397ACC);
        GameplayCameraFixture::Put(dialog,0x54,std::uint32_t(1));
        GameplayCameraFixture::Put(dialog,0x30,p+1);GameplayCameraFixture::Put(dialog,0x34,p+2);
        assert(!external().camera);
        GameplayCameraFixture::Put(dialog,0x30,p);const auto world=external();assert(world.camera==e);
        GameplayCameraFixture::Put(dialog,0x54,std::uint32_t(0));assert(!external().camera);
        GameplayCameraFixture::Put(dialog,0x54,std::uint32_t(1));
        GameplayCameraFixture::Put(dialog,0x30,p+1);GameplayCameraFixture::Put(dialog,0x34,p);assert(external().camera==e);
        // Exercise the production root/copy/projection eligibility together:
        // native event flags lack player bit26; no auxiliary camera may inherit
        // the exception merely because it reuses the selected root or space.
        RenderView::SpaceSources sources;constexpr unsigned generation=7;
        const auto eligible=[&](std::uintptr_t source,std::uintptr_t root,std::uint32_t flags){
            return RenderView::PlayerRoot(world.camera,world.root,source,root)&&
                ScriptedCamera::TrackedPerspective(source,world.camera,flags);
        };
        assert(eligible(e,world.root,0x00480000));sources.Remember(47,e,generation);
        const auto source=sources.Camera(47,generation);
        const bool rootUsed=eligible(source,world.root,0x00480000);
        const bool projectionUsed=ScriptedCamera::TrackedPerspective(source,world.camera,0);
        assert(GameplayFramePolicy::Choose(false,true,rootUsed,projectionUsed,true)==GameplayFramePolicy::Output::Stereo);
        assert(!eligible(e+1,world.root,0x00480000)&&!eligible(e,world.root+1,0x00480000));
        assert(!eligible(e,world.root,0x00480001));
        sources.Forget(47,generation);sources.Remember(47,e+1,generation);
        assert(!ScriptedCamera::TrackedPerspective(sources.Camera(47,generation),world.camera,0));
        GameplayCameraFixture::Put(data,0x6974,std::uintptr_t(0));GameplayCameraFixture::Put(data,0x69A8,std::uintptr_t(0));
    }
    const auto inspect=[&]{return ScriptedCamera::Inspect(base,d,p,read);};
    using V=ScriptedCamera::View;
    assert(inspect()==V::None);
    f.Mode(1);player[0x104D]=0;
    assert(inspect()==V::FirstPerson); // Real ledge state: console camera, no FF5/action.
    assert(GameplayCamera::NativeTraversalAllowed(base,d,p,read));
    player[0x104D]=1;assert(inspect()==V::None);
    assert(!GameplayCamera::NativeTraversalAllowed(base,d,p,read));
    player[0x104D]=0;f.controller[0x21]=4;
    assert(!GameplayCamera::NativeTraversalAllowed(base,d,p,read));f.controller[0x21]=5;
    f.Mode(2);assert(!GameplayCamera::NativeTraversalAllowed(base,d,p,read));
    {
        using Personal=GameplayCamera::PersonalAction;
        unsigned char manager[8]{},action[0x40]{};
        GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
        GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
        GameplayCameraFixture::Put(action,0xC,p);
        const auto personal=[&]{return GameplayCamera::Personal(base,p,read);};
        for(const auto [id,table]:{std::pair{0x10000001u,0x3916CCu},std::pair{0x10000002u,0x39165Cu}}){
            GameplayCameraFixture::Put(action,4,id);GameplayCameraFixture::Put(action,0,base+table);
            assert(personal()==Personal::ChangeClothes);
            assert(ScriptedCamera::Inspect(base,d,p,read,personal())==V::FirstPerson);
        }
        struct Authored {unsigned id,store,table;Personal kind;};
        for(const auto& test:{Authored{0x1000000Fu,0x209FCD,0x39259C,Personal::UseKeyCard},
                Authored{0x10000024u,0x20B204,0x3927C4,Personal::ElectricalPanel},
                Authored{0x10000027u,0x20BCC0,0x392BAC,Personal::ElectricalPanel}}){
            GameplayCameraFixture::Put(action,4,test.id);
            GameplayCameraFixture::Put(action,0,base+test.table);
            const auto readStore=[&](std::uintptr_t at,auto& value){
                if constexpr(sizeof(value)==6){
                    if(at==base+test.store){
                        unsigned char instruction[]{0xC7,0,0,0,0,0};
                        const auto vtable=static_cast<std::uint32_t>(base+test.table);
                        std::memcpy(instruction+2,&vtable,sizeof(vtable));
                        std::memcpy(&value,instruction,sizeof(instruction));return true;
                    }
                }
                return read(at,value);
            };
            const auto kind=GameplayCamera::Personal(base,p,readStore);
            assert(kind==test.kind&&ScriptedCamera::Inspect(base,d,p,readStore,kind)==V::FirstPerson);
            GameplayCameraFixture::Put(action,0,base+test.table+4);
            assert(GameplayCamera::Personal(base,p,readStore)==Personal::None);
        }
        GameplayCameraFixture::Put(action,4,GameplayCamera::PickLockId);
        GameplayCameraFixture::Put(action,0,base+0x39183C);GameplayCameraFixture::Put(action,0x10,p);
        assert(personal()==Personal::PickLock);
        f.Mode(7);GameplayCameraFixture::Put(f.controller,0xB0,reinterpret_cast<std::uintptr_t>(f.strategy));
        assert(ScriptedCamera::Inspect(base,d,p,read,personal())==V::FirstPerson);
        f.Mode(8);GameplayCameraFixture::Put(f.controller,0xB4,reinterpret_cast<std::uintptr_t>(f.strategy));
        assert(ScriptedCamera::Inspect(base,d,p,read,personal())==V::Scene);
        GameplayCameraFixture::Put(action,0x10,p+1);assert(personal()==Personal::None);
        GameplayCameraFixture::Put(player,0x17C,std::uintptr_t(0));f.Mode(2);
    }
    {
        unsigned char manager[8]{},hit[0xA0]{};
        GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
        GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(hit));
        GameplayCameraFixture::Put(hit,0,base+NativeMeleeAction::Tables[0]);GameplayCameraFixture::Put(hit,0xC,p);
        for(int mode:{1,2})for(unsigned char forced:{0,1})for(unsigned char cinematic:{0,1}){
            f.Mode(mode);player[0xFF5]=forced;player[0x88]=cinematic;assert(inspect()==V::FirstPerson);
        }
        player[0xFF5]=0;player[0x88]=1;
        GameplayCameraFixture::Put(hit,0xC,p+1);assert(inspect()==V::Scene); // Another actor cannot claim the player's FPS view.
        GameplayCameraFixture::Put(hit,0xC,p);GameplayCameraFixture::Put(hit,0,base+NativeMeleeAction::Tables[1]);
        for(unsigned stage:{0u,1u,3u,4u,6u}){
            GameplayCameraFixture::Put(hit,0x50,stage);GameplayCameraFixture::Put(hit,0x14,p+1);
            assert(inspect()==V::FirstPerson); // Same knife class, a free or unpaired strike.
        }
        GameplayCameraFixture::Put(hit,0x50,5u);
        assert(inspect()==V::Scene); // Dedicated finishers retain their separate observer policy.
        GameplayCameraFixture::Put(hit,0,base+NativeMeleeAction::Tables[0]);
        f.Mode(8);GameplayCameraFixture::Put(f.controller,0xB4,reinterpret_cast<std::uintptr_t>(f.strategy));
        assert(inspect()==V::Scene); // Real dialogue camera is never replaced by this exception.
        GameplayCameraFixture::Put(player,0x17C,std::uintptr_t(0));player[0xFF5]=player[0x88]=0;
    }
    for(int mode=1;mode<=9;++mode){
        const auto slot=ScriptedCamera::StrategySlot(mode);f.Mode(mode);
        if(slot)GameplayCameraFixture::Put(f.controller,slot,reinterpret_cast<std::uintptr_t>(f.strategy));
        player[0xFF5]=player[0x88]=1;
        assert(inspect()==(mode==3||mode==9?V::None:mode==6||mode==8?V::Scene:V::FirstPerson));
        if(slot){GameplayCameraFixture::Put(f.controller,slot,std::uintptr_t(1));assert(inspect()==V::None);
            GameplayCameraFixture::Put(f.controller,slot,reinterpret_cast<std::uintptr_t>(f.strategy));}
        player[0xFF5]=0;
        if(mode==7||mode==8)assert(inspect()==V::Scene);
    }
    {
        unsigned char manager[32]{},action[64]{};
        GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
        GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
        GameplayCameraFixture::Put(action,0xC,p);
        GameplayCameraFixture::Put(action,0x14,std::uintptr_t(1));
        GameplayCameraFixture::Put(action,0x18,std::uintptr_t(2));
        for(unsigned type:{0x1000001Au,0x10000044u}){
            GameplayCameraFixture::Put(action,4,type);
            assert(ScriptedCamera::RifleCase(p,read));
        }
        GameplayCameraFixture::Put(action,0xC,p+1);
        assert(!ScriptedCamera::RifleCase(p,read));
        GameplayCameraFixture::Put(player,0x17C,std::uintptr_t(0));
    }
    f.Mode(5);player[0xFF5]=player[0x88]=1;
    assert(inspect()==V::FirstPerson);
    assert(!GameplayCamera::Allowed(base,d,p,read)&&!GameplayCamera::ControlsAllowed(base,d,p,read));
    f.controller[0x21]=4;assert(inspect()==V::None);f.controller[0x21]=5;
    f.controller[0xC4]=0;assert(inspect()==V::None);f.controller[0xC4]=1;
    GameplayCameraFixture::Put(data,0x6978,std::uintptr_t(1));assert(inspect()==V::None);
    GameplayCameraFixture::Put(data,0x6978,reinterpret_cast<std::uintptr_t>(camera));
    GameplayCameraFixture::Put(camera,0x2C,std::uint32_t(0x04000001));assert(inspect()==V::None);
    GameplayCameraFixture::Put(camera,0x2C,std::uint32_t(0));assert(inspect()==V::None);
    GameplayCameraFixture::Put(camera,0x2C,std::uint32_t(0x04000000));
    const auto fail=[](std::uintptr_t,auto&){return false;};assert(ScriptedCamera::Inspect(base,d,p,fail)==V::None);
    f.Mode(0);assert(inspect()==V::None);

    GameUI::Snapshot s{};s.player=p;s.playerKnown=s.guiKnown=s.pauseKnown=s.ragdollKnown=s.cinematicKnown=true;
    s.camera=GameplayCamera::State::Scripted;
    assert(ScriptedCamera::DialogOnScreen(s,V::Scene,8,true,false));
    assert(!ScriptedCamera::DialogOnScreen(s,V::Scene,8,true,true));
    assert(!ScriptedCamera::DialogOnScreen(s,V::Scene,8,false,false));
    assert(!ScriptedCamera::DialogOnScreen(s,V::Scene,6,true,false));
    assert(!ScriptedCamera::DialogOnScreen(s,V::FirstPerson,8,true,false));
    s.paused=true;assert(!ScriptedCamera::DialogOnScreen(s,V::Scene,8,true,false));s.paused=false;
    assert(ScriptedCamera::Select(s,V::FirstPerson,true,true)==V::FirstPerson);
    assert(ScriptedCamera::Select(s,V::Scene,true,true)==V::Scene);
    assert(ScriptedCamera::Select(s,V::FirstPerson,false,true)==V::None);
    assert(ScriptedCamera::Select(s,V::Scene,true,false)==V::None);
    auto blocked=[&]{assert(ScriptedCamera::Select(s,V::FirstPerson,true,true)==V::None);assert(ScriptedCamera::Select(s,V::Scene,true,true)==V::None);};
    s.movie=true;blocked();s.movie=false;s.paused=true;blocked();s.paused=false;
    s.windows=1;blocked();
    s.topKnown=true;s.topPauses=false;
    assert(ScriptedCamera::Select(s,V::Scene,true,true)==V::Scene);
    assert(ScriptedCamera::Select(s,V::FirstPerson,true,true)==V::FirstPerson);
    s.inventoryWindow=true;blocked();s.inventoryWindow=false;s.topPauses=true;blocked();
    s.windows=0;s.ragdoll=true;blocked();s.ragdoll=false;
    s.player=0;blocked();s.player=p;s.pauseKnown=false;blocked();s.pauseKnown=true;
    s.guiKnown=false;blocked();s.guiKnown=true;s.requiem=Requiem::Phase::Lying;blocked();s.requiem=Requiem::Phase::None;
    s.camera=GameplayCamera::State::Scope;blocked();
    s.camera=GameplayCamera::State::Player;
    assert(ScriptedCamera::Select(s,V::FirstPerson,true,true)==V::FirstPerson);
    assert(ScriptedCamera::Select(s,V::Scene,true,true)==V::None);
    assert(ScriptedCamera::Select(s,V::Scene,true,true,true)==V::Scene);
    s.paused=true;assert(ScriptedCamera::Select(s,V::Scene,true,true,true)==V::None);s.paused=false;
    s.camera=GameplayCamera::State::Unknown;
    assert(GameUI::Decide(s).mode==GameUI::Mode::Recovery);
    assert(ScriptedCamera::Select(s,V::NativeAction,true,false)==V::NativeAction);
    assert(ScriptedCamera::Select(s,V::NativeAction,false,false)==V::None);
    s.mapVisible=true;assert(ScriptedCamera::Select(s,V::NativeAction,true,false)==V::None);s.mapVisible=false;
    s.camera=GameplayCamera::State::Scripted;
    assert(ScriptedCamera::HideThirdPersonBody(V::FirstPerson,true,true));
    assert(!ScriptedCamera::HideThirdPersonBody(V::Scene,true,true));
    assert(!ScriptedCamera::HideThirdPersonBody(V::FirstPerson,false,true));
    assert(!ScriptedCamera::HideThirdPersonBody(V::FirstPerson,true,false));

    unsigned char manager[8]{},action[16]{};
    GameplayCameraFixture::Put(player,0x17C,reinterpret_cast<std::uintptr_t>(manager));
    GameplayCameraFixture::Put(manager,4,reinterpret_cast<std::uintptr_t>(action));
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000004));
    GameplayCameraFixture::Put(action,0xC,p);f.Mode(7);player[0xFF5]=0;
    GameplayCameraFixture::Put(f.controller,0xB0,reinterpret_cast<std::uintptr_t>(f.strategy));
    assert(inspect()==V::FirstPerson); // Player-owned traversal need not set FF5.
    for(unsigned id:{0x1000001Au,0x10000044u}){GameplayCameraFixture::Put(action,4,id);assert(inspect()==V::Scene);}
    GameplayCameraFixture::Put(action,4,std::uint32_t(0x10000004));
    GameplayCameraFixture::Put(action,0xC,p+1);assert(inspect()==V::Scene);
    // Climbing follows actor root height, not an animated orbit or head bone.
    unsigned char geometry[0x54]{};const float axes[9]{0,0,1,0,1,0,1,0,0};
    GameplayCameraFixture::Put(player,4,reinterpret_cast<std::uintptr_t>(geometry));std::memcpy(geometry,axes,sizeof(axes));
    NativeActionView anchor;const float eye[12]{0,0,1,0,1,0,1,0,0,0,170,0},origin[3]{};
    assert(anchor.Remember(p,7,read,eye,origin,0));
    const float climbed[3]{30,120,40};std::memcpy(geometry+0x24,climbed,sizeof(climbed));
    float output[12]{},tracking[3]{},drop=0;assert(anchor.Apply(p,7,read,100,output,tracking,drop));
    assert(output[9]==30&&output[10]==290&&output[11]==40);
    assert(!anchor.Apply(p,8,read,100,output,tracking,drop));
    std::puts("Scripted VR: native strategies, render-only input gates, scene/menu/movie separation, actor-root climb and body visibility PASS");
}
