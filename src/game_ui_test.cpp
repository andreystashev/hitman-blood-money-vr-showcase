#include "game_ui.hpp"
#include "gameplay_frame_policy.hpp"
#include <cassert>
#include <cstdio>
#include <map>
#include <initializer_list>

int main(){
    using namespace GameUI;
    Snapshot s{};s.data=1;s.player=2;s.playerKnown=s.guiKnown=s.pauseKnown=true;
    s.cinematicKnown=s.ragdollKnown=true;s.camera=GameplayCamera::State::Player;
    auto state=Decide(s);assert(state.mode==Mode::Gameplay&&!state.flat&&state.nativeListsAllowed);
    assert(NativeListScene(s,true)&&!NativeListScene(s,false));
    s.mapVisible=true;state=Decide(s);
    assert(state.mode==Mode::Menu&&state.flat&&!state.nativeInventoryAllowed&&!state.nativeListsAllowed&&state.utilityView);
    assert(!NativeListScene(s,true));
    assert(GameplayFramePolicy::Choose(state.flat,false,false,false,true,true)==GameplayFramePolicy::Output::Flat);
    s.camera=GameplayCamera::State::Scope;assert(!Decide(s).opticalOverlay);
    s.camera=GameplayCamera::State::Player;s.mapVisible=false;
    s.windows=1;s.topKnown=true;s.topPauses=false;
    state=Decide(s);assert(state.mode==Mode::Menu&&state.flat&&state.nativeListsAllowed);
    assert(NativeListScene(s,true)); // Non-pausing native HUD stays over the world.
    s.contextWindow=true;state=Decide(s);
    assert(state.mode==Mode::Gameplay&&!state.flat&&NativeListScene(s,false));
    s.paused=true;assert(Decide(s).flat&&!NativeListScene(s,false));s.paused=false;
    s.contextWindow=false;
    s.topPauses=true;state=Decide(s);assert(state.mode==Mode::Menu&&!state.nativeListsAllowed);
    s.briefingWindow=true;assert(Decide(s).utilityView);s.briefingWindow=false;
    assert(!Decide(s).utilityView);
    assert(!NativeListScene(s,true)); // A held selection must not absorb a pause/map window.
    s.inventoryWindow=true;s.paused=true;
    assert(NativeListScene(s,true)); // Verified InventoryMenu pauses simulation, not VR rendering.
    assert(Decide(s).flat&&!Decide(s).nativeListsAllowed); // Input policy remains paused.
    s.topKnown=false;assert(!NativeListScene(s,true));
    s.topKnown=true;s.inventoryWindow=false;s.paused=false;
    s.camera=GameplayCamera::State::Scripted;s.cinematic=true;
    assert(Decide(s).mode==Mode::Menu); // Death/results menu over its background camera.
    s.windows=0;s.cinematic=false;s.camera=GameplayCamera::State::Player;s.ragdoll=true;
    state=Decide(s);assert(state.mode==Mode::Menu&&state.flat&&!state.nativeListsAllowed);
    assert(!NativeListScene(s,true)); // Death is never a list-rendering exception.
    s.ragdoll=false;s.paused=true;
    state=Decide(s);assert(state.mode==Mode::Menu&&state.nativeInventoryAllowed&&!state.nativeListsAllowed);
    assert(NativeListScene(s,true)); // Native action lists can pause without an XML window.
    s.paused=false;s.player=0;s.camera=GameplayCamera::State::Unknown;
    state=Decide(s);assert(state.mode==Mode::Menu&&state.flat&&!state.nativeListsAllowed&&!state.nativeInventoryAllowed);
    assert(!NativeListScene(s,true));
    // Newspaper/front-end remains visible without an XML stack or player camera.
    s.guiKnown=false;state=Decide(s);assert(state.mode==Mode::Menu&&state.flat);
    assert(GameplayFramePolicy::Choose(state.flat,false,false,false,true)==GameplayFramePolicy::Output::Flat);
    s.movie=true;assert(Decide(s).mode==Mode::Movie);
    s.guiKnown=true;s.windows=1;assert(Decide(s).mode==Mode::Menu);
    s.windows=0;s.movie=false;s.player=2;s.camera=GameplayCamera::State::Scripted;
    assert(Decide(s).mode==Mode::Scripted&&Decide(s).flat);
    s.camera=GameplayCamera::State::Scope;s.windows=1;s.topKnown=true;s.topPauses=false;
    state=Decide(s);assert(state.mode==Mode::Gameplay&&!state.flat&&state.opticalOverlay);
    assert(!NativeListScene(s,true)); // Scope retains its separate camera/projection.
    s.topKnown=false;assert(Decide(s).mode==Mode::Menu); // An unreadable overlay cannot enable fire.
    s.windows=0;s.camera=GameplayCamera::State::Unknown;
    state=Decide(s);assert(state.mode==Mode::Recovery&&state.flat&&!state.nativeListsAllowed);
    s.camera=GameplayCamera::State::Player;s.ragdollKnown=false;
    assert(Decide(s).mode==Mode::Recovery);
    state=Decide({});assert(state.mode==Mode::Recovery&&state.flat);
    // Exercise the native top-window name reader, not just its policy flag.
    // Only the exact, terminated native InventoryMenu name bypasses the quad.
    std::map<std::uintptr_t,unsigned char> memory;
    const auto put=[&](std::uintptr_t address,const auto& value){
        const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i)memory[address+i]=bytes[i];
    };
    const auto read=[&](std::uintptr_t address,auto& value){
        auto* bytes=reinterpret_cast<unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i) {
            const auto found=memory.find(address+i);if(found==memory.end())return false;
            bytes[i]=found->second;
        }
        return true;
    };
    constexpr std::uintptr_t exe=0x400000,data=0x1000000,menu=0x1100000,gui=0x1200000,top=0x1300000;
    put(exe+0x42083c,data);put(data+0xa40,std::uintptr_t(0));put(data+0xa1c,menu);
    put(menu+4,gui);put(gui+0x31c,std::uint32_t(1));put(gui+0x324,top);put(top+0x8e,std::uint8_t(1));
    constexpr std::uint32_t map=0x1400000,mapWindow=0x1500000,entity=0x1600000;
    put(data+0xA54,map);put(map,std::uint32_t(exe+0x3A08E4));
    put(map+0x24,mapWindow);put(mapWindow,std::uint32_t(exe+0x37FE04));
    put(mapWindow+4,entity);put(entity+0x3C,std::uint32_t(0x29100002));
    assert(Read(exe,read).mapVisible);
    put(entity+0x3C,std::uint32_t(0x29100802));assert(!Read(exe,read).mapVisible);
    put(entity+0x3C,std::uint32_t(0x29100002));
    put(mapWindow,std::uint32_t(0xBAD));assert(!Read(exe,read).mapVisible);
    put(mapWindow,std::uint32_t(exe+0x37FE04));memory.erase(entity+0x3C);
    assert(!Read(exe,read).mapVisible); // Stale or unreadable map cannot trap input in a menu.
    char name[64]="InventoryMenu";put(top+4,name);
    assert(Read(exe,read).inventoryWindow);
    for(const char* briefing:{"BriefingStandalone","MissionBriefing","ObjectiveDetailsStandalone"}){
        std::strcpy(name,briefing);put(top+4,name);assert(Read(exe,read).briefingWindow);
    }
    std::strcpy(name,"IngameMenu");put(top+4,name);assert(!Read(exe,read).inventoryWindow);
    assert(!Read(exe,read).briefingWindow);
    std::strcpy(name,"InventoryMenuOther");put(top+4,name);assert(!Read(exe,read).inventoryWindow);
    for(const char* overlay:{"ActionMenu","PickupMenu","ContainerMenu"}){std::strcpy(name,overlay);put(top+4,name);assert(Read(exe,read).contextWindow);}
    std::strcpy(name,"IngameMenu");put(top+4,name);assert(!Read(exe,read).contextWindow);
    std::memset(name,'X',sizeof(name));put(top+4,name);assert(!Read(exe,read).inventoryWindow);
    std::strcpy(name,"InventoryMenu");put(top+4,name);memory.erase(top+63);
    assert(!Read(exe,read).inventoryWindow); // Unreadable name retains the flat menu.
    // Exact native paired-hostage action keeps VR controls/render permission.
    constexpr std::uintptr_t hero=0x2000000,actionManager=0x2100000,action=0x2200000,controller=0x2300000,camera=0x2400000,strategy=0x2500000;
    put(hero+0x17C,actionManager);put(actionManager+4,action);put(action,exe+0x3923E0);
    put(action+4,NativeHostageAction::Grab);put(action+0x10,hero);put(action+8,std::uintptr_t(0x2600000));
    assert(NativeHostageAction::Owns(exe,hero,read));
    put(hero+0xB50,controller);put(controller,exe+0x38D99C);put(controller+0xD0,std::int32_t(1));
    put(controller+0x24,camera);put(data+0x6978,camera);put(hero+0xFF5,std::uint8_t(1));
    put(controller+0x21,std::uint8_t(5));put(controller+0xC4,std::uint8_t(1));put(hero+0x88,std::uint8_t(1));
    put(controller+0x98,strategy);put(controller+0xA4,strategy);
    assert(GameplayCamera::Allowed(exe,data,hero,read));
    assert(GameplayCamera::NativeActionViewAllowed(exe,data,hero,read));
    put(action+0x10,std::uintptr_t(0x999));assert(!NativeHostageAction::Owns(exe,hero,read));
    assert(!GameplayCamera::Allowed(exe,data,hero,read)); // IDs alone never authorize a cinematic.
    put(action+0x10,hero);put(action,exe+0x392438);put(action+4,NativeHostageAction::Release);
    put(action+0x0C,hero);put(action+0x10,std::uintptr_t(0x2600000));
    assert(NativeHostageAction::Owns(exe,hero,read));
    put(action+4,NativeHostageAction::Grab);assert(!NativeHostageAction::Owns(exe,hero,read));

    // Real hold after the entry animation: no current action remains.
    put(actionManager+4,std::uintptr_t(0));put(hero+0x1050,std::uint32_t(0x2600000));
    put(0x2600000,std::uint32_t(exe+0x380000));
    put(exe+0x380000+0x120,std::uint32_t(exe+0xE7770));put(0x2600000+0x9D9,std::uint8_t(4));
    assert(NativeHostageAction::Owns(exe,hero,read));
    assert(GameplayCamera::Allowed(exe,data,hero,read));
    put(0x2600000+0x9D9,std::uint8_t(0));assert(!NativeHostageAction::Owns(exe,hero,read));

    // Actual gameplay still uses the strict stereo publication gate.
    assert(GameplayFramePolicy::Choose(false,true,true,false,true)==GameplayFramePolicy::Output::Drop);
    std::puts("UI policy: owned native lists in VR, exact inventory window, paused input gates, results/death/movie/optical menus and strict scene capture PASS");
}
