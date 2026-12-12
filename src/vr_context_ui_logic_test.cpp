#include "vr_context_ui_logic.hpp"
#include "vr_context_ui_labels.hpp"
#include "subtitle_layout.hpp"
#include "item_caption.hpp"
#include "pda_logic.hpp"
#include "dry_fire_hint.hpp"
#include "context_menu_logic.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <cwchar>
#include <type_traits>
int main(){
    {
        using namespace VRContextUILogic;
        VRContextUI::Wrist wrist[2]{};VRContextUI::Hint hint{};hint.position[0]=30;
        wrist[0].valid=wrist[1].valid=1;wrist[1].position[0]=32;
        assert(HintHand(hint,wrist)==1); // A right-hand reach cannot advertise at the left wrist.
        wrist[1].valid=0;assert(HintHand(hint,wrist)==0);
        wrist[0].valid=0;assert(HintHand(hint,wrist)==-1);
        HelpGesture help;assert(!help.Tick(true,100));assert(!help.Tick(true,399));assert(help.Tick(true,400));
        assert(help.Tick(true,10400)); // Still discoverable while looking; no permanent timeout.
        assert(!help.Tick(false,10401));assert(!help.Tick(true,10500));assert(help.Tick(true,10800));
        assert(std::wcscmp(ControlPrompt,L"Hold Y for actions")==0);
        hint.ref=42;hint.primary=VRContextUI::Action::ReloadRight;assert(PreviewHint(hint));
        hint.primary=VRContextUI::Action::Open;assert(PreviewHint(hint));
        VRContextUI::Frame hands{};hands.wrist[1].valid=1;
        auto& item=hands.hint;item.ref=99;item.nativeOwner=2;item.position[0]=80;
        item.key[0]=VRContextUI::Key::Grip;item.primary=VRContextUI::Action::PickupWeapon;
        VRContextUI::Hint reload{};reload.ref=11;reload.nativeOwner=2;reload.primary=VRContextUI::Action::ReloadRight;
        reload.key[0]=VRContextUI::Key::A;
        const auto pickup=NearbyPrompt(hands,reload);
        assert(pickup.WorldPickup()&&pickup.hand==1&&pickup.hint->position[0]==80);
        hands.wrist[1].valid=0;assert(!NearbyPrompt(hands,reload).hint);
        hands.wrist[1].valid=1;item={};
        assert(NearbyPrompt(hands,reload).hint==&reload&&!NearbyPrompt(hands,reload).WorldPickup());
        auto& shield=hands.nativeHint;shield.ref=20;shield.nativeOwner=2;shield.primary=VRContextUI::Action::GrabShield;
        shield.key[0]=VRContextUI::Key::Grip;
        assert(!PreviewHint(shield));
        std::wcscpy(shield.caption[0],L"Human Shield");
        item.ref=22;item.primary=VRContextUI::Action::Use;item.nativeCommand=3;item.key[0]=VRContextUI::Key::Y;
        std::wcscpy(item.caption[0],L"Talk");
        const auto hostage=NearbyPrompt(hands,reload);
        assert(hostage.hint==&shield&&hostage.hand==1&&!hostage.WorldPickup());
        assert(NativeActionPrompt(hands)==&item);
        const auto label=VRContextUILabels::Describe(shield,0);
        assert(!std::wcscmp(label.key,L"GRIP")&&!std::wcscmp(label.verb,L"Human Shield"));
        hands.holsterMask=2;
        std::wcscpy(hands.item[1].name,L"Silverballer");
        assert(!HolsterLabel(hands,1));
        hands.reveal=Info|Actions;
        assert(!HolsterLabel(hands,0)&&HolsterLabel(hands,1));
        hands.item[1].type=6;
        assert(!HolsterLabel(hands,1)); // An occupied hand keeps its own card.
    }
    {
        using namespace VRContextUILogic;
        VRContextUI::Wrist wrist{};wrist.valid=1;wrist.position[0]=50;wrist.position[1]=-30;
        float head[3]{},view[9]{1,0,0,0,1,0,0,0,-1};HandAnchor panel{};
        assert(NearHand(wrist,head,view,100,20,10,panel));const auto original=panel;
        wrist.position[2]+=15;assert(NearHand(wrist,head,view,100,20,10,panel));
        assert(panel.center[2]==original.center[2]+15);
        const float facing[9]{-1,0,0,0,0,1,0,1,0};std::memcpy(wrist.basis,facing,sizeof(facing));wrist.position[1]=0;
        Panel prompt{};
        assert(!ControlPromptAnchor(wrist,100,head,view,0,prompt)); // The left hand never duplicates the entry prompt.
        assert(ControlPromptAnchor(wrist,100,head,view,1,prompt));
        wrist.basis[0]=1;
        assert(!ControlPromptAnchor(wrist,100,head,view,1,prompt));
        wrist.valid=0;assert(!ControlPromptAnchor(wrist,100,head,view,1,prompt));wrist.valid=1;
        wrist.position[1]=-30;const auto at=panel;const float turned[9]{0,0,1,0,1,0,1,0,0};
        assert(NearHand(wrist,head,turned,100,20,10,panel));
        assert(!std::memcmp(at.center,panel.center,sizeof(panel.center))); // Looking does not drag the HUD away.
        wrist.valid=0;assert(!NearHand(wrist,head,view,100,20,10,panel));
    }
    {
        VRContextUI::Frame frame{};frame.menu.open=1;
        frame.hint.ref=1;frame.hint.primary=VRContextUI::Action::Clothes;
        frame.nativeHint.ref=2;VRContextUILogic::RemoveActionCards(frame);
        assert(!frame.hint.ref&&!frame.nativeHint.ref&&frame.menu.open);
        frame.hint.ref=3;frame.hint.primary=VRContextUI::Action::PickupWeapon;frame.hint.key[0]=VRContextUI::Key::Grip;
        VRContextUILogic::RemoveActionCards(frame);assert(frame.hint.ref==3);

    }
    {
        VRContextUILogic::ActionMenuAnchor menu;float view[]{0,0,1,0,1,0,1,0,0},head[]{10,170,20},car[]{0,0,0};
        menu.Update(1,view,head,100,7,car);const float height=menu.center[1];
        car[1]=300;head[1]+=260; // The cabin rises 3m while the player crouches 40cm.
        menu.Update(1,view,head,100,7,car);assert(std::fabs(menu.center[1]-height-300)<.001f);
        head[1]-=30;menu.Update(1,view,head,100,7,car);assert(std::fabs(menu.center[1]-height-300)<.001f);
        car[1]=-100;menu.Update(1,view,head,100,7,car);assert(std::fabs(menu.center[1]-height+100)<.001f);
        VRContextUILogic::StableHint stable;VRContextUI::Hint hint{};hint.ref=42;hint.primary=VRContextUI::Action::Use;hint.position[1]=100;
        stable.Tick(hint,1000);const float shift[]{0,20,0};assert(stable.Tick({},1100,shift).position[1]==120);
        assert(!stable.Tick({},1300,shift).ref); // Transport cannot prolong stale target authority/visibility.
    }
    {
        VRContextUI::Frame frame{};frame.carrierRef=7;frame.units=100;
        frame.carrierPosition[1]=-450;
        frame.wrist[0].valid=frame.sidePouch[0].valid=frame.weaponAmmo[1].valid=frame.pdaWorld.valid=frame.pouch.valid=1;
        frame.wrist[0].position[1]=10;frame.wrist[1].position[1]=20;frame.hint.position[1]=30;
        const float differentCarrier[]{0,-422,0},teleport[]{0,999,0};
        assert(!VRContextUILogic::FollowCarrier(frame,8,differentCarrier));
        assert(!VRContextUILogic::FollowCarrier(frame,7,teleport));
        assert(VRContextUILogic::FollowCarrier(frame,7,differentCarrier));
        assert(frame.wrist[0].position[1]==38&&frame.wrist[1].position[1]==20&&frame.hint.position[1]==30);
        assert(frame.sidePouch[0].position[1]==28&&frame.weaponAmmo[1].position[1]==28&&
               frame.pdaWorld.position[1]==28&&frame.pouch.position[1]==28);
        assert(VRContextUILogic::FollowCarrier(frame,7,differentCarrier)&&frame.wrist[0].position[1]==38);
    }
    {
        VRContextUI::Frame frame{};frame.units=100;frame.carrierRef=7;frame.carrierPosition[1]=100;
        frame.weaponAmmo[0].valid=1;frame.weaponAmmo[0].position[1]=240;
        VRContextUI::Wrist wrist{};wrist.valid=1;wrist.position[1]=270;
        const float wristCarrier[]{0,130,0},eyeCarrier[]{0,160,0};
        assert(!VRContextUILogic::MatchWristCarrier(wrist,8,wristCarrier,frame));
        assert(VRContextUILogic::MatchWristCarrier(wrist,7,wristCarrier,frame)&&wrist.position[1]==240);
        frame.wrist[0]=wrist;
        assert(VRContextUILogic::FollowCarrier(frame,7,eyeCarrier)&&frame.wrist[0].position[1]==300&&frame.weaponAmmo[0].position[1]==300);
    }
    {
        VRContextUILogic::StereoHudView hud{{0,150,0},{0,0,1,0,1,0,1,0,0},{{-.032f,0,0},{.032f,0,0}},{{.8f,1,1,1},{1,.8f,1,1}}};
        const float nearWrist[]{14,147,30};
        float wrist[2][2]{},world[2][2]{};
        assert(hud.Project(nearWrist,100,true,wrist)&&hud.Project(nearWrist,100,false,world));
        assert(std::fabs((wrist[0][0]+wrist[1][0])-(world[0][0]+world[1][0]))<.001f);
        assert(wrist[0][0]-world[0][0]<0&&wrist[1][0]-world[1][0]>0);
        float left=0,right=0;
        assert(VRContextUILogic::FitStereoAxis(90,86,10,82,0,left)&&left==82);
        assert(VRContextUILogic::FitStereoAxis(90,86,10,82,1,right)&&right==78);
        assert(!VRContextUILogic::FitStereoAxis(60,20,20,40,0,left));
    }
    {
        const float offset[2][3]{{-.032f,.01f,.02f},{.036f,-.01f,-.03f}};
        float fov[2][4]{{.8f,1.1f,.8f,.7f},{1.15f,.85f,.87f,.75f}};
        const auto left=SubtitleLayout::ForEye(offset,fov,0),right=SubtitleLayout::ForEye(offset,fov,1);
        assert(std::fabs(left.x-right.x)>.04f&&std::fabs(left.y-right.y)>.005f);
        assert(left.maxWidth==right.maxWidth);
        const SubtitleLayout::Placement placements[]{left,right};
        for(unsigned eye=0;eye<2;++eye){
            const auto p=placements[eye];
            const float depth=SubtitleLayout::Distance+offset[eye][2];
            const float h=fov[eye][0]+fov[eye][1],v=fov[eye][2]+fov[eye][3];
            assert(std::fabs(offset[eye][0]+depth*(p.x*h-fov[eye][0]))<.0001f);
            assert(std::fabs(offset[eye][1]+depth*(fov[eye][2]-p.y*v)+.38f*SubtitleLayout::Distance)<.0001f);
            assert(std::fabs(p.scaleX*depth*h-2*SubtitleLayout::Distance)<.0001f);
            assert(std::fabs(p.scaleY*depth*v-2*SubtitleLayout::Distance)<.0001f);
            const float halfWidth=.5f*p.maxWidth*p.scaleX;
            assert(p.x-halfWidth>=.039f&&p.x+halfWidth<=.961f);
        }
        fov[0][3]=fov[1][3]=.25f;
        const auto narrowLeft=SubtitleLayout::ForEye(offset,fov,0),narrowRight=SubtitleLayout::ForEye(offset,fov,1);
        assert(narrowLeft.y<=.791f&&narrowRight.y<=.791f);
        fov[0][0]=0;
        const auto flat=SubtitleLayout::ForEye(offset,fov,0);
        assert(flat.x==.5f&&flat.y==.69f&&flat.scaleX==1.f&&flat.scaleY==1.f&&flat.maxWidth==.76f);
    }
    {
        VRContextUILogic::ActionMenuAnchor menu;float view[]{0,0,1,0,1,0,1,0,0},head[]{10,170,20};
        menu.Update(1,view,head,100);const auto x=menu.center[0],z=menu.center[2],height=menu.center[1]-head[1];
        for(unsigned i=0;i<100;++i){head[1]+=.4f;head[0]+=.1f;menu.Update(1,view,head,100);
            assert(std::fabs(menu.center[1]-head[1]-height)<.001f&&menu.center[0]==x&&menu.center[2]==z);}
        head[1]-=80;menu.Update(1,view,head,100);assert(std::fabs(menu.center[1]-head[1]-height)<.001f);
        menu.Update(2,view,head,100);assert(std::fabs(menu.center[0]-head[0])<.001f);
    }

    {
        ContextMenuLogic::State menu;using E=ContextMenuLogic::Event;
        assert(menu.Tick({true,true,false,0,1000})==E::None);
        menu.Tick({true,false,false,0,1010});assert(menu.Tick({true,true,false,0,1020})==E::Open);menu.Begin(10);
        menu.Tick({true,true,false,-1,1100});assert(!menu.Visible()&&menu.selected==0);
        assert(menu.Tick({true,false,false,0,1110})==E::Tap);
        assert(menu.Tick({true,true,false,0,1200})==E::Open);menu.Begin(10);
        menu.Tick({true,true,false,-1,1459});assert(!menu.Visible()&&menu.selected==0);
        menu.Tick({true,true,false,0,1460});assert(menu.Visible()&&menu.selected==0);
        menu.Tick({true,true,false,-1,1470});assert(menu.selected==1);
        menu.Tick({true,true,false,-1,1819});assert(menu.selected==1);
        menu.Tick({true,true,false,-1,1820});assert(menu.selected==2);
        assert(menu.Tick({true,false,false,0,1830})==E::Confirm);
        assert(menu.Tick({true,true,false,0,1840})==E::Open);menu.Begin(2);
        assert(menu.Tick({true,false,true,0,1850})==E::Cancel);
        menu.BeginSubmenu(4);
        assert(menu.Visible()&&!menu.held&&menu.selected==0);
        assert(menu.Tick({true,false,false,0,1860})==E::None&&menu.Visible());
        assert(menu.Tick({true,true,false,0,1870})==E::Open&&menu.Visible());
        assert(menu.Tick({true,false,false,0,1880})==E::Confirm);
        VRContextUI::Menu visible{};visible.first=4;visible.count=7;visible.total=12;visible.selected=8;
        assert(visible.Entry(0)==0&&visible.Entry(1)==4&&visible.SelectedRow()==5);
    }
    {
        VRContextUILogic::StableHint stable;VRContextUI::Hint hint{};hint.ref=42;hint.primary=VRContextUI::Action::Use;
        assert(stable.Tick(hint,1000).ref==42);assert(stable.Tick({},1100).ref==42);
        assert(stable.Tick(hint,1200).ref==42);assert(!stable.Tick({},1421).ref);
        hint.nativeCommand=12;assert(stable.Tick(hint,1500).nativeCommand==12);
        hint.nativeCommand=28;assert(stable.Tick(hint,1510).nativeCommand==12);
        assert(stable.Tick(hint,1610).nativeCommand==28);
    }
    {
        using DryFireHint::Need;
        using DryFireHint::FromAmmo;
        assert(FromAmmo(0,false,false,true)==Need::Reload);
        assert(FromAmmo(8,false,false,true)==Need::Rack);
        assert(FromAmmo(0,true,false,true)==Need::None);
        assert(FromAmmo(4,false,true,true)==Need::None);
        assert(FromAmmo(4,false,false,false)==Need::None);
        DryFireHint::Tracker t;
        const auto trigger=[&](Need need,float value,unsigned time){return t.Tick(1,2,need,true,value,time);};
        assert(trigger(Need::Reload,1,100)==Need::None); // Held through equip.
        assert(trigger(Need::Reload,0,110)==Need::None);
        assert(trigger(Need::Reload,1,120)==Need::None);
        assert(trigger(Need::Reload,1,130)==Need::None);
        assert(trigger(Need::Reload,0,140)==Need::None);
        assert(trigger(Need::Reload,1,150)==Need::Reload);
        assert(trigger(Need::Rack,1,160)==Need::None); // An inserted magazine resets the count.
        assert(trigger(Need::Rack,0,170)==Need::None);
        assert(trigger(Need::Rack,1,180)==Need::None);
        assert(trigger(Need::Rack,0,190)==Need::None);
        assert(trigger(Need::Rack,1,200)==Need::Rack);
        assert(trigger(Need::Rack,0,4201)==Need::None);
        assert(trigger(Need::None,0,4210)==Need::None);
        assert(t.Tick(1,3,Need::Rack,false,1,4220)==Need::None);
    }
    using namespace VRContextUI;using namespace VRContextUILogic;
    {Hint hint{};hint.ref=42;hint.primary=Action::Stow;hint.key[0]=Key::ReleaseGrip;
        hint.secondary=Action::Stow;hint.key[1]=Key::X;
        assert(Offers(hint,Action::Stow,Key::X)&&Offers(hint,Action::Stow,Key::ReleaseGrip));
        assert(!Offers(hint,Action::Stow,Key::A)&&!Offers(hint,Action::Use,Key::X));
        hint.ref=0;assert(!Offers(hint,Action::Stow,Key::X));}
    Frame f{};f.enabled=1;f.tick=1000;assert(Fresh(f,1100));assert(!Fresh(f,1121));f.enabled=0;assert(!Fresh(f,1000));
    f.enabled=1;f.units=std::numeric_limits<float>::quiet_NaN();assert(!Fresh(f,1000));
    Dwell d;Hint h{};h.ref=10;h.primary=Action::PickupWeapon;assert(d.Alpha(h,1000)==0);assert(d.Alpha(h,1099)==0);assert(d.Alpha(h,1220)==1);
    h.ref=11;assert(d.Alpha(h,1221)==0);h.primary=Action::Drag;assert(d.Alpha(h,1330)==0);assert(d.Alpha({},1400)==0);
    h.ref=12;h.primary=Action::Use;h.nativeCommand=28;assert(d.Alpha(h,1500)==0);assert(d.Alpha(h,1720)==1);
    h.nativeCommand=27;assert(d.Alpha(h,1721)==0); // Same lid, a newly offered native command.
    Wrist w{};w.valid=1;const float basis[9]{-1,0,0,0,0,1,0,1,0};std::memcpy(w.basis,basis,sizeof(basis));w.position[0]=50;
    float head[3]{};const float view[9]{1,0,0,0,1,0,0,0,1};Panel panel{};
    assert(PalmPanel(w,100,head,view,panel));
    w.basis[0]=1;assert(!PalmPanel(w,100,head,view,panel));w.basis[0]=-1;
    w.position[1]=-50;assert(!PalmPanel(w,100,head,view,panel));w.position[1]=0;
    w.position[0]=150;assert(!PalmPanel(w,100,head,view,panel));w.position[0]=50;
    w.valid=0;assert(!PalmPanel(w,100,head,view,panel));w.valid=1;
    w.basis[0]=4;assert(!PalmPanel(w,100,head,view,panel));w.basis[0]=-1;
    PDA::DrawGesture gesture;const bool yes[2]{true,true},up[2]{false,false};float trigger[2]{0,0};
    assert(gesture.Tick(true,yes,up,trigger,0,0,1000)==-1);
    trigger[0]=1;assert(gesture.Tick(true,yes,yes,trigger,0,0,1100)==-1&&gesture.mask==1);
    assert(gesture.Tick(true,yes,yes,trigger,0,0,1499)==-1);
    assert(gesture.Tick(true,yes,yes,trigger,0,0,1500)==0);
    assert(gesture.Tick(true,yes,yes,trigger,0,0,2000)==-1); // One draw per neutral/rearm cycle.
    trigger[0]=0;gesture.Tick(true,yes,up,trigger,0,0,2100);trigger[0]=1;
    assert(gesture.Tick(true,yes,yes,trigger,1,0,2200)==-1&&!gesture.mask); // A held body/weapon wins.
    trigger[0]=0;gesture.Tick(true,yes,up,trigger,0,0,2300);trigger[0]=1;gesture.Tick(true,yes,yes,trigger,0,0,2400);
    assert(gesture.Tick(false,yes,yes,trigger,0,0,2800)==-1&&!gesture.mask);
    assert(gesture.Tick(true,yes,yes,trigger,0,0,3200)==-1); // No draw on focus restoration with held buttons.
    PDA::State pda;const bool tracked[2]{true,true},holding[2]{true,true},released[2]{false,true},missing[2]{false,false};
    assert(pda.Tick(1,10,true,tracked,holding,0,0)==1);
    assert(pda.Tick(1,10,true,missing,released,0)==1); // Tracking loss cannot release or clone a held PDA.
    assert(pda.Tick(1,10,false,tracked,released,0)==1); // Paused menus retain ownership.
    assert(pda.Tick(1,10,true,tracked,released,0)==0);
    assert(pda.Tick(1,10,true,tracked,holding,2,1)==0); // Occupied hand refuses a draw.
    assert(pda.Tick(1,10,true,tracked,holding,0,1)==2);
    assert(pda.Tick(1,10,true,tracked,holding,0,0)==1); // Exactly one PDA after hand transfer.
    assert(pda.Tick(1,10,true,tracked,holding,1)==0); // Native takeover puts the virtual object away.
    assert(pda.Tick(1,10,true,tracked,holding,0,0)==1);
    assert(pda.Tick(1,11,true,tracked,holding,0)==0); // New scene cannot inherit a held device.
    Panel device{};assert(DevicePose(w,100,device));assert(device.center[0]<w.position[0]&&device.center[1]>w.position[1]);
    // Real Glacier eye frame: forward +X, up +Y, camera right -Z.
    // The previous fixture used +Z and therefore accepted a mirrored screen.
    assert(device.right[2]<-.99f&&device.up[1]>.99f);
    assert(w.position[0]-device.center[0]>=5.f); // Keep the back of the case beyond the palm/finger volume.
    const std::uintptr_t exe=0x400000,player=0x1234,data=0x200000,osd=0x300000;
    float hp=.65f,tension=72,health=0,alarm=0;std::uintptr_t table=exe+0x39FFE4,live=player;
    auto read=[&](std::uintptr_t at,auto& out){
        if(at==exe+0x42083C){const auto value=data;std::memcpy(&out,&value,std::min(sizeof(out),sizeof(value)));return true;}
        if(at==data+0xA40){std::memcpy(&out,&live,std::min(sizeof(out),sizeof(live)));return true;}
        if(at==data+0xA4C){const auto value=osd;std::memcpy(&out,&value,std::min(sizeof(out),sizeof(value)));return true;}
        if(at==osd){std::memcpy(&out,&table,std::min(sizeof(out),sizeof(table)));return true;}
        if(at==osd+0xBC){std::memcpy(&out,&hp,std::min(sizeof(out),sizeof(hp)));return true;}
        if(at==osd+0x18C){std::memcpy(&out,&tension,std::min(sizeof(out),sizeof(tension)));return true;}return false;
    };
    assert(Vitals(exe,player,read,health,alarm)&&std::fabs(health-.65f)<.001f&&std::fabs(alarm-.72f)<.001f);
    live=0;assert(!Vitals(exe,player,read,health,alarm));live=player;table=exe+1;assert(!Vitals(exe,player,read,health,alarm));table=exe+0x39FFE4;
    hp=-1;assert(!Vitals(exe,player,read,health,alarm));hp=.5f;tension=101;assert(!Vitals(exe,player,read,health,alarm));tension=std::numeric_limits<float>::quiet_NaN();assert(!Vitals(exe,player,read,health,alarm));
    wchar_t caption[64]{};auto noRead=[](std::uintptr_t,auto&){return false;};
    assert(ItemCaption::Get(0x400000,6,caption,noRead)&&!std::wcscmp(caption,L"M4"));
    const char nativeName[]="Item_MobilePhone_01";
    auto captionRead=[&](std::uintptr_t at,auto& value){
        std::uint32_t n=0;if(at==0x8031E0)n=0xCC;else if(at==0x8031E4)n=0x810000;
        else if(at>=0x810000&&at<0x810000+sizeof(nativeName)){value=static_cast<std::decay_t<decltype(value)>>(nativeName[at-0x810000]);return true;}else return false;
        value=static_cast<std::decay_t<decltype(value)>>(n);return true;
    };
    assert(ItemCaption::Get(0x400000,0xCC,caption,captionRead)&&!std::wcscmp(caption,L"MobilePhone"));
    assert(!ItemCaption::Get(0x400000,0xCC,caption,noRead)&&!caption[0]);
    assert(!ItemCaption::Get(0x400000,-1,caption,captionRead));
    std::puts("VR context UI: fresh snapshots, gaze/wrist orientation, dwell and native OSD fields PASS");
}
