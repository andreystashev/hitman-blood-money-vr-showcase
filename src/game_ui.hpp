#pragma once
#include "game_address.hpp"
#include "game_layout.hpp"
#include "gameplay_camera.hpp"
#include <cstdint>
#include <cstring>

// One read-only policy for rendering and Touch input. XML windows alone miss
// front-end/results frames and the period between death and its menu opening.
namespace GameUI {
constexpr std::uint32_t MaxWindows=32;
enum class Mode { Recovery, Gameplay, Menu, Movie, Scripted };
struct Snapshot {
    std::uintptr_t data=0,player=0,gui=0;
    bool playerKnown=false,guiKnown=false,pauseKnown=false,paused=false;
    bool cinematicKnown=false,cinematic=false,ragdollKnown=false,ragdoll=false;
    Requiem::Phase requiem=Requiem::Phase::None;
    bool creditsWindow=false,mapVisible=false,briefingWindow=false,closet=false;
    bool movie=false,topKnown=false,topPauses=true,inventoryWindow=false,contextWindow=false;
    std::uint32_t windows=0;
    GameplayCamera::State camera=GameplayCamera::State::Unknown;
};
struct State {
    Mode mode=Mode::Recovery;
    bool flat=true,nativeListsAllowed=false,nativeInventoryAllowed=false,opticalOverlay=false;
    std::uint32_t windows=0;
    bool requiemView=false,requiemWake=false,map=false,closet=false,utilityView=false;
};
inline const char* Name(Mode mode) {
    switch(mode){
    case Mode::Gameplay:return "gameplay";
    case Mode::Menu:return "menu";
    case Mode::Movie:return "movie";
    case Mode::Scripted:return "scripted";
    default:return "recovery";
    }
}
inline State Decide(const Snapshot& s) {
    State out{};out.windows=s.guiKnown?s.windows:0;out.closet=s.closet;
    out.utilityView=s.player&&(s.mapVisible||s.briefingWindow);
    if(s.mapVisible){out.mode=Mode::Menu;out.map=true;return out;}
    out.opticalOverlay=s.guiKnown&&s.windows>0&&s.topKnown&&!s.topPauses&&
        s.camera==GameplayCamera::State::Scope;
    const bool playerCamera=s.camera==GameplayCamera::State::Player||s.camera==GameplayCamera::State::Scope;
    out.nativeInventoryAllowed=s.player&&playerCamera&&s.pauseKnown&&
        s.cinematicKnown&&!s.cinematic&&s.ragdollKnown&&!s.ragdoll&&!s.movie&&s.guiKnown;
    // A native inventory may itself pause the game. Only retain an already
    // owned RMB list; don't let that pause become ordinary context/game input.
    out.nativeListsAllowed=out.nativeInventoryAllowed&&!s.paused&&
        (!s.windows||out.opticalOverlay||(s.topKnown&&!s.topPauses));
    // M13 credits are part of the playable heartbeat scene, not its pause menu.
    if(s.requiem!=Requiem::Phase::None&&s.player&&s.pauseKnown&&!s.paused&&
       s.guiKnown&&(!s.windows||(s.topKnown&&s.creditsWindow))&&!s.movie) {
        out.mode=Mode::Scripted;out.flat=false;out.nativeListsAllowed=out.nativeInventoryAllowed=false;
        out.requiemView=true;out.requiemWake=s.requiem==Requiem::Phase::Lying;return out;
    }
    // An actual menu must win over its underlying death/cinematic camera.
    const bool contextOverlay=out.nativeListsAllowed&&s.contextWindow&&s.topKnown&&!s.topPauses;
    if((s.guiKnown&&s.windows&&!out.opticalOverlay&&!contextOverlay)||
       (s.pauseKnown&&s.paused)||(s.ragdollKnown&&s.ragdoll))out.mode=Mode::Menu;
    else if(s.movie)out.mode=Mode::Movie;
    else if(s.playerKnown&&!s.player)out.mode=Mode::Menu;
    else if((s.cinematicKnown&&s.cinematic)||s.camera==GameplayCamera::State::Scripted)out.mode=Mode::Scripted;
    else if(out.nativeListsAllowed)out.mode=Mode::Gameplay;
    out.flat=out.mode!=Mode::Gameplay;
    return out;
}
// Rendering exception only. Selection ownership comes from the Touch input
// module; it must never grant movement/fire/interaction through a native pause.
// A real pause/map/briefing window still wins over a briefly retained RMB hold.
inline bool NativeListScene(const Snapshot& s,bool owned) {
    return !s.mapVisible&&(owned||(s.contextWindow&&!s.paused&&s.topKnown&&!s.topPauses))&&Decide(s).nativeInventoryAllowed&&s.camera==GameplayCamera::State::Player&&
        (!s.windows||(s.topKnown&&(!s.topPauses||s.inventoryWindow)));
}
template<class Reader> Snapshot Read(std::uintptr_t exe,Reader read) {
    Snapshot s{};std::uintptr_t menu=0,sys=0,engine=0,top=0,modifier=0,ragdoll=0;
    std::uint8_t value=0;
    if(read(GameAddress::At(exe,0x42083C),s.data)&&s.data){
        s.playerKnown=read(s.data+0xA40,s.player);
        // CIngameMap owns a ZGUIObj outside IngameMenu's XML stack. Native
        // ZGUIObj::Show delegates to entity flags +3C: 0x800 means hidden.
        // Verified live with M open/close (29100002 / 29100802).
        std::uint32_t map=0,table=0,window=0,windowTable=0,entity=0;
        std::uint32_t flags=0;
        s.mapVisible=read(s.data+0xA54,map)&&map&&read(map,table)&&table==GameAddress::At(exe,0x3A08E4)&&
            read(map+0x24,window)&&window&&read(window,windowTable)&&windowTable==GameAddress::At(exe,0x37FE04)&&
            read(window+4,entity)&&entity&&read(entity+0x3C,flags)&&!(flags&0x800);

        s.guiKnown=read(s.data+0xA1C,menu)&&menu&&read(menu+4,s.gui)&&s.gui&&
            read(s.gui+0x31C,s.windows)&&s.windows<=MaxWindows;
        // Verified GetTopWindow uses the stack's current index, not count-1.
        if(s.guiKnown&&s.windows)s.topKnown=read(s.gui+0x320+4*s.windows,top)&&top&&read(top+0x8E,value);
        if(s.topKnown)s.topPauses=value!=0;
        if(s.topKnown) {
            char name[64]{};
            // ZGUIBase's inline name at +4. Native input manager 6721FD opens
            // exactly "InventoryMenu"; IngameMenu/briefings use other windows.
            if(read(top+4,name)&&std::memchr(name,0,sizeof(name))){
                s.creditsWindow=std::strcmp(name,"CreditsMenu")==0;
                s.inventoryWindow=std::strcmp(name,"InventoryMenu")==0;
                s.contextWindow=std::strcmp(name,"PickupMenu")==0||std::strcmp(name,"ActionMenu")==0||std::strcmp(name,"ContainerMenu")==0;
                // Exact window names from menu/briefing.xml in the mission archives.
                s.briefingWindow=std::strcmp(name,"BriefingStandalone")==0||std::strcmp(name,"MissionBriefing")==0||
                    std::strcmp(name,"ObjectiveDetailsStandalone")==0;
            }
        }
    }
    s.pauseKnown=read(GameAddress::At(exe,0x420820),sys)&&sys&&read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&read(engine+0xBC,value);
    if(s.pauseKnown)s.paused=value!=0;
    if(s.playerKnown&&!s.player){s.cinematicKnown=s.ragdollKnown=true;}
    else if(s.playerKnown){
        s.cinematicKnown=read(s.player+0x88,value);if(s.cinematicKnown)s.cinematic=value!=0;
        s.ragdollKnown=read(s.player+0x84,modifier)&&modifier&&read(modifier+0x308,ragdoll);
        if(s.ragdollKnown&&ragdoll){s.ragdollKnown=read(ragdoll+0x21B,value);s.ragdoll=s.ragdollKnown&&value!=0;}
        s.camera=GameplayCamera::Inspect(exe,s.data,s.player,read,true);
        if(NativeHostageAction::Owns(exe,s.player,read)){s.cinematicKnown=true;s.cinematic=false;}
        s.closet=NativeCloset::Observation(exe,s.data,s.player,read);
        if(s.closet){s.cinematicKnown=true;s.cinematic=false;}
        // IsInScopeMode also accepts the player's fake-scope flag while the
        // controller keeps its ordinary strategy. Do not classify its HUD as
        // a menu, but require a verified player camera before this exception.
        if(s.camera==GameplayCamera::State::Player&&read(s.player+0xB70,value)&&value)
            s.camera=GameplayCamera::State::Scope;
    }
    s.requiem=Requiem::Read(exe,s.data,read);
    // Existing verified Bink object: also available before game data/player.
    std::uintptr_t movie=0,table=0,handle=0;
    s.movie=read(GameAddress::At(exe,0x5AD140),movie)&&movie&&read(movie,table)&&table==GameAddress::At(exe,0x3857AC)&&
        read(movie+0x1B0,value)&&value&&read(movie+0x1C8,handle)&&handle;
    return s;
}
template<class Reader> State Inspect(std::uintptr_t exe,Reader read) {return Decide(Read(exe,read));}
}
