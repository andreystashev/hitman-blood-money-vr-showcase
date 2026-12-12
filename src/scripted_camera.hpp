#pragma once
#include "game_address.hpp"
#include "game_layout.hpp"
#include "game_ui.hpp"
#include "render_view.hpp"
#include "math.hpp"

// Render-only classification. Never changes engine camera mode, input gates,
// native action ownership or IK eligibility.
namespace ScriptedCamera {
enum class View { None, FirstPerson, Scene, NativeAction };
inline const char* Name(View view){
    if(view==View::FirstPerson)return "first-person";
    if(view==View::Scene)return "scene";
    return view==View::NativeAction?"native-action":"none";
}
inline bool DialogOnScreen(const GameUI::Snapshot& screen,View native,int mode,bool enabled,bool observer){
    // Native dialog shots can cut away from the fixed tracked scene origin.
    // Present the completed native image, as for movies, without a world-root
    // prerequisite. This never changes game input or native camera ownership.
    return enabled&&!observer&&mode==8&&native==View::Scene&&
        GameUI::Decide(screen).mode==GameUI::Mode::Scripted;
}
inline unsigned StrategySlot(int mode){
    // Verified SetCameraMode jump table at VA 5DF2A8 in the supported EXE.
    switch(mode){case 1:return 0xA4;case 2:return 0xA0;case 4:case 5:return 0xA8;
    case 6:return 0xAC;case 7:return 0xB0;case 8:return 0xB4;default:return 0;}
}
struct ExternalWorld {std::uintptr_t camera=0,root=0;};
inline bool TrackedPerspective(std::uintptr_t camera,std::uintptr_t external,std::uint32_t flags){
    return RenderView::PerspectivePlayerCamera(flags)||(camera&&camera==external&&!(flags&1u));
}
// A player dialogue can temporarily render a different native shot without
// exposing the event camera. Only that verified dialogue may use the mono
// fallback when no complete tracked world view was rendered this frame.
template<class Reader> bool PlayerDialog(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    std::uintptr_t dialog=0,table=0,first=0,second=0;std::uint32_t playing=0;
    return data&&player&&read(data+0x69A8,dialog)&&dialog&&read(dialog,table)&&table==GameAddress::At(exe,0x397ACC)&&
        read(dialog+0x54,playing)&&(playing&1u)&&read(dialog+0x30,first)&&read(dialog+0x34,second)&&
        (first==player||second==player);
}
template<class Reader> bool RifleCase(std::uintptr_t player,Reader read){
    std::uintptr_t manager=0,action=0,owner=0,box=0,item=0;unsigned id=0;
    return player&&read(player+0x17C,manager)&&manager&&read(manager+4,action)&&action&&
        read(action+4,id)&&(id==0x1000001A||id==0x10000044)&&read(action+0xC,owner)&&owner==player&&
        read(action+0x14,box)&&box&&read(action+0x18,item)&&item&&item!=box;
}
inline bool DialogFallback(bool playerDialog,bool root,bool projection){return playerDialog&&!(root&&projection);}

// ZCutSequence replaces the renderer's camera list independently of the
// player's ZHM3Camera and ZHM3DialogControl. Activate (VA5443D0) increments
// renderer+300 at VA544522; Deactivate (VA544640) decrements it at VA544707.
// In the Opera reception scene the player remains in ordinary mode1, +88 and
// the dialogue playing bit stay clear, and no Bink copy is made. The native
// completed image is available, but the old player's projection is not.
template<class Reader> unsigned CutsequenceDepth(std::uintptr_t exe,Reader read){
    std::uintptr_t system=0,renderer=0,table=0;std::int32_t depth=0;
    return exe&&read(GameAddress::At(exe,0x420820),system)&&system&&read(system+GameLayout::SystemRendererOffset(),renderer)&&renderer&&
        read(renderer,table)&&table==GameAddress::At(exe,0x3638EC)&&read(renderer+0x300,depth)&&depth>0&&depth<=16?
        unsigned(depth):0;
}
inline bool CutsequenceFallback(unsigned depth,int mode,bool observer,bool root,bool projection){
    // The conservative exception covers this verified native takeover only.
    // Working VR dialogues, action observers and traversal keep their view;
    // ordinary incomplete gameplay frames remain subject to strict checking.
    return depth&&mode==1&&!observer&&!(root&&projection);
}

template<class Reader> ExternalWorld ExternalScene(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    // ReHitman ZHM3GameData names +6974 as the event camera, distinct from
    // +6978 (player camera). Verified event IsActive at VA5E8390 reads these
    // two bytes. Its perspective flags need not carry the player-camera bit26.
    std::uintptr_t event=0,table=0,root=0;std::uint32_t flags=1;
    unsigned char active=0,suspended=1,cinematic=0;
    if(!exe||!data||!player||!read(data+0x6974,event)||!event||!read(event,table)||table!=GameAddress::At(exe,0x38ED24)||
       !read(event+0x1BC,active)||!active||!read(event+0x691,suspended)||suspended||
       !read(event+0x2C,flags)||(flags&1u)||!read(event+4,root)||!root||!read(player+0x88,cinematic))return {};
    std::uintptr_t controller=0;int mode=0;
    const bool nativeScene=read(player+0xB50,controller)&&controller&&read(controller+0xD0,mode)&&
        (mode==6||mode==8)&&GameplayCamera::Inspect(exe,data,player,read,true)==GameplayCamera::State::Scripted;
    if(!cinematic&&!nativeScene){
        // ZHM3DialogControl::StartDialog (645550) stores its two participants
        // at +30/+34 and sets IsPlaying's bit0 at +54. Ambient NPC dialogue
        // cannot capture the player's VR camera.
        std::uintptr_t dialog=0,first=0,second=0;std::uint32_t playing=0;
        if(!read(data+0x69A8,dialog)||!dialog||!read(dialog,table)||table!=GameAddress::At(exe,0x397ACC)||
           !read(dialog+0x54,playing)||!(playing&1u)||!read(dialog+0x30,first)||!read(dialog+0x34,second)||
           (first!=player&&second!=player))return {};
    }
    return {event,root};
}
template<class Reader> View Inspect(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read,
                                   GameplayCamera::PersonalAction personal=GameplayCamera::PersonalAction::None){
    if(!exe||!data||!player||Requiem::Read(exe,data,read)!=Requiem::Phase::None)return View::None;
    if(NativeCloset::Observation(exe,data,player,read))return View::FirstPerson;
    if(NativeHostageAction::Owns(exe,player,read))return View::None; // Existing paired-view policy owns it.
    std::uintptr_t controller=0,table=0,camera=0,owned=0,current=0,expected=0;
    int mode=0;std::uint32_t flags=0;unsigned char ready=0,active=0,forced=0,cinematic=0;
    if(!read(player+0xB50,controller)||!controller||!read(controller,table)||table!=GameAddress::At(exe,0x38D99C)||
       !read(controller+0x21,ready)||ready!=5||!read(controller+0xC4,active)||!active||
       !read(controller+0xD0,mode)||!read(data+0x6978,camera)||!camera||
       !read(controller+0x24,owned)||owned!=camera||!read(controller+0x98,current)||!current||
       !read(player+0xFF5,forced)||!read(player+0x88,cinematic))return View::None;
    if(!read(camera+0x2C,flags)||!RenderView::PerspectivePlayerCamera(flags))return View::None;
    const auto slot=StrategySlot(mode);
    if(!slot||!read(controller+slot,expected)||!expected)return View::None;
    const bool personalMode=mode==1||mode==2||mode==4||mode==5||mode==7;
    if(personalMode&&personal!=GameplayCamera::PersonalAction::None){
        // A verified local action can run while SetCameraMode changes the
        // active strategy. Accept only another player-owned camera slot.
        for(unsigned candidate:{slot,0xA0u,0xA4u,0xA8u,0xB0u}){
            std::uintptr_t strategy=0;
            if(read(controller+candidate,strategy)&&current==strategy)return View::FirstPerson;
        }
    }
    if(current!=expected)return View::None;
    // A short ordinary weapon strike can set cinematic +88 without a forced
    // camera bit. It still owns the player's normal strategy, not a scene.
    std::uintptr_t manager=0,action=0;
    if((mode==1||mode==2)&&read(player+0x17C,manager)&&manager&&read(manager+4,action)&&
       NativeMeleeAction::Ordinary(exe,player,action,read))return View::FirstPerson;
    if((mode==1||mode==2)&&GameplayCamera::PickingLock(player,read))return View::FirstPerson;
    if(mode==1&&GameplayCamera::NativeTraversalAllowed(exe,data,player,read))return View::FirstPerson;
    if(mode==6||mode==8)return View::Scene; // Bullet/event and dialog strategies.
    if(mode==7){
        std::uintptr_t manager=0,action=0,owner=0;std::uint32_t id=0;
        const bool playerAction=read(player+0x17C,manager)&&manager&&read(manager+4,action)&&action&&
            read(action+4,id)&&(id&0xF0000000u)==0x10000000u&&read(action+0xC,owner)&&owner==player;
        if(playerAction&&(id==0x1000001A||id==0x10000044))return View::Scene; // Native suitcase/rifle assembly.
        return forced||playerAction?View::FirstPerson:View::Scene;
    }
    if(mode==4||mode==5)return View::FirstPerson; // Two native observation/traversal variants.
    if(forced)return View::FirstPerson;
    return cinematic?View::Scene:View::None;
}
inline View Select(const GameUI::Snapshot& screen,View view,bool traversal,bool scenes,bool externalScene=false,bool personal=false){
    // A movie, pause, dead player, actual window or incomplete state must win.
    const bool overlay=screen.windows&&screen.topKnown&&!screen.topPauses&&!screen.inventoryWindow;
    if(!screen.playerKnown||!screen.player||!screen.pauseKnown||screen.paused||
       !screen.guiKnown||(screen.windows&&!overlay)||!screen.ragdollKnown||screen.ragdoll||
       !screen.cinematicKnown||screen.movie||screen.mapVisible||screen.requiem!=Requiem::Phase::None||
       screen.camera==GameplayCamera::State::Scope)return View::None;
    const auto mode=GameUI::Decide(screen).mode;
    // Mode4 can keep the ordinary gameplay classification during traversal.
    // Still select the render-only body/eye policy for this verified action.
    if(view==View::NativeAction&&traversal&&!screen.windows&&mode==GameUI::Mode::Recovery)return view;
    if(view==View::FirstPerson&&traversal&&personal&&!screen.windows&&mode==GameUI::Mode::Recovery)return view;
    if(mode!=GameUI::Mode::Scripted&&!(mode==GameUI::Mode::Gameplay&&(view==View::FirstPerson||view==View::NativeAction||(view==View::Scene&&externalScene)))&&
       !(overlay&&screen.camera==GameplayCamera::State::Scripted))return View::None;
    if(view==View::NativeAction)return traversal?view:View::None;
    return view==View::FirstPerson?(traversal?view:View::None):view==View::Scene?(scenes?view:View::None):View::None;
}
inline bool HideThirdPersonBody(View view,bool mainPass,bool ownGeometry){
    return view==View::FirstPerson&&mainPass&&ownGeometry;
}
// A real-time dialogue is a stationary world view with HMD free look. Native
// shot/orbit animation must not move its origin or rotate it under the viewer.
// Entry head pose is local to this scene; the gameplay calibration is intact.
struct SceneAnchor {
    std::uintptr_t scene=0,camera=0;std::uint32_t calibration=0;
    bool ready=false,carrierReady=false;float carrierY=0,view[12]{};HeadPose reference{};
    void Reset(){*this={};}
    void FollowCarrier(float y,float units,float output[12]){
        if(!ready||!std::isfinite(y)||!std::isfinite(units)||units<=0)return;
        if(carrierReady&&std::fabs(y-carrierY)<=2*units){view[10]+=y-carrierY;output[10]+=y-carrierY;}
        carrierY=y;carrierReady=true;
    }
    bool Apply(std::uintptr_t level,std::uintptr_t owner,std::uint32_t zero,const HeadPose& head,
               const float native[12],float output[12],HeadPose& trackingZero){
        if(!level||!owner||!zero||!head.valid)return false;
        for(unsigned a=0;a<12;++a)if(!std::isfinite(native[a]))return false;
        // Native dialogue shots may swap camera objects while the same
        // conversation owns the view. Keep the first nearby anchor until
        // the scripted-view lease ends; Reset is called on ordinary frames.
        if(!ready||scene!=level||calibration!=zero){
            scene=level;camera=owner;calibration=zero;reference=head;
            std::memcpy(view,native,sizeof(view));ready=true;
        }
        std::memcpy(output,view,sizeof(view));trackingZero=reference;return true;
    }
};

// Expand only the main target's full-width cinematic viewport. Shadow/mirror
// subtargets, scopes, movies and ordinary gameplay retain their viewport.
inline bool FullscreenViewport(bool scripted,unsigned width,unsigned height,float& x,float& y,float& w,float& h){
    if(!scripted||width<64||height<64||width>16384||height>16384||
       !std::isfinite(x)||!std::isfinite(y)||!std::isfinite(w)||!std::isfinite(h)||
       x<0||x>1||w<float(width)-1||w>float(width)+1||y<0||y>height*.35f||h<height*.4f||h>height+1)return false;
    x=y=0;w=float(width);h=float(height);return true;
}

// ZRenderWintelD3D::SetLetterBox at VA468770 writes +2BA. Its viewport
// routine at VA488CF0 shrinks the scene while this bit is set. Override only
// the current render frame and preserve any native setter calls inside it.
struct LetterboxLease {
    std::uintptr_t renderer=0,table=0;unsigned char requested=0;bool active=false;
    template<class Reader,class Writer> bool Begin(std::uintptr_t who,Reader read,Writer write){
        if(active)return renderer==who;
        std::uintptr_t identity=0;unsigned char value=0;
        if(!who||!read(who,identity)||!identity||!read(who+0x2BA,value)||value>1)return false;
        const unsigned char off=0;if(value&&!write(who+0x2BA,off))return false;
        renderer=who;table=identity;requested=value;active=true;return true;
    }
    unsigned char Native(std::uintptr_t who,unsigned char value){
        if(!active||renderer!=who)return value;
        requested=value;return 0;
    }
    template<class Reader,class Writer> bool End(Reader read,Writer write){
        if(!active)return true;
        std::uintptr_t identity=0;unsigned char current=0;
        const bool valid=read(renderer,identity)&&identity==table&&read(renderer+0x2BA,current);
        // Native updates all pass through the verified setter. A foreign write
        // or replaced renderer cannot receive our saved flag.
        const bool restored=valid&&(current!=0||write(renderer+0x2BA,requested));
        *this={};return restored;
    }
};
}
