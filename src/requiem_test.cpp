#include "requiem_view.hpp"
#include "game_ui.hpp"
#include <cassert>
#include <map>
#include <cstdio>
#include <cstring>
int main(){
    std::map<std::uintptr_t,unsigned char> memory;
    const auto put=[&](std::uintptr_t at,const auto& value){const auto* p=reinterpret_cast<const unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i)memory[at+i]=p[i];};
    const auto read=[&](std::uintptr_t at,auto& value){auto* p=reinterpret_cast<unsigned char*>(&value);
        for(unsigned i=0;i<sizeof(value);++i){auto it=memory.find(at+i);if(it==memory.end())return false;p[i]=it->second;}return true;};
    const auto byte=[&](std::uintptr_t at,unsigned v){put(at,std::uint8_t(v));};
    constexpr std::uintptr_t exe=0x400000,data=0x1000000,level=0x1100000,player=0x1200000,geom=0x1300000;
    put(data+0xA48,level);put(level,exe+0x3B074C);byte(level+0x5E5,0);byte(level+0x5E6,0);byte(level+0x61C,1);
    using P=Requiem::Phase;
    assert(Requiem::Read(exe,data,read)==P::Lying);
    byte(level+0x5E5,1);assert(Requiem::Read(exe,data,read)==P::Rising);
    byte(level+0x5E6,1);assert(Requiem::Read(exe,data,read)==P::Rising);
    byte(level+0x61C,0);assert(Requiem::Read(exe,data,read)==P::None);
    put(level,exe+0x3B074D);assert(Requiem::Read(exe,data,read)==P::None);
    put(level,exe+0x3B074C);byte(level+0x5E5,2);assert(Requiem::Read(exe,data,read)==P::None);
    const auto write=[&](std::uintptr_t at,const auto& value){put(at,value);return true;};
    byte(level+0x5E5,0);byte(level+0x5E6,0);put(data+0xA40,player);
    const float maximum=190,health=1,motion[3]{10,20,30};
    put(player+0xFA8,maximum);put(player+0xFA4,health);put(player+0x79C,motion);
    assert(Requiem::Wake(exe,data,player,read,write));
    float hp=0,previous=0;assert(read(player+0xFA4,hp)&&hp==maximum);
    assert(read(level+0x5F8,previous)&&previous==12);
    // The next native M13 tick now takes its full-health movement branch.
    assert(std::min(hp*.995f+5,maximum)==maximum&&std::fabs(previous-motion[0])>.5f);
    float unchanged[3]{};assert(read(player+0x79C,unchanged)&&unchanged[0]==10);
    byte(level+0x5E5,1);assert(!Requiem::Wake(exe,data,player,read,write));
    byte(level+0x5E5,0);assert(!Requiem::Wake(exe,data,player+4,read,write));
    put(player+0xFA8,1001.f);assert(!Requiem::Wake(exe,data,player,read,write));put(player+0xFA8,maximum);
    Requiem::WakeButton button;
    assert(!button.Tick(true,true,true)); // Held on scene entry cannot wake.
    assert(!button.Tick(true,true,false));assert(button.Tick(true,true,true));
    assert(!button.Tick(true,true,true));assert(!button.Tick(false,true,false));
    assert(!button.Tick(true,false,true)); // Lost controller cannot request recovery.
    GameUI::Snapshot ui{};ui.player=player;ui.pauseKnown=ui.guiKnown=true;ui.requiem=P::Lying;
    auto state=GameUI::Decide(ui);assert(state.requiemView&&state.requiemWake&&!state.flat&&!state.nativeListsAllowed);
    ui.windows=1;ui.topKnown=true;ui.creditsWindow=true;assert(GameUI::Decide(ui).requiemWake);
    ui.creditsWindow=false;assert(!GameUI::Decide(ui).requiemView);
    ui.creditsWindow=true;ui.paused=true;assert(!GameUI::Decide(ui).requiemWake);
    ui.paused=false;ui.requiem=P::Rising;assert(GameUI::Decide(ui).requiemView&&!GameUI::Decide(ui).requiemWake);
    ui.movie=true;assert(!GameUI::Decide(ui).requiemView);
    const float identity[9]{0,0,1,0,1,0,1,0,0},point[3]{100,20,300};
    put(player+4,geom);put(geom,identity);put(geom+0x24,point);put(geom+0x50,std::uintptr_t(0));
    Requiem::View view;float output[12]{0,0,-1,0,1,0,-1,0,0,100,190,300},tracking[3]{};
    const float head[3]{.2f,1.6f,-.1f},neutral[3]{0,1.7f,0};
    assert(view.Apply(P::Lying,player,1,100,head,neutral,read,output,tracking));
    assert(output[1]<0&&HandsMath::Detail::Orthonormal(output,false));
    assert(std::fabs(tracking[0]-.2f)<.001f&&std::fabs(tracking[1]+.1f)<.001f);
    assert(std::hypot(output[9]-point[0],output[11]-point[2])>130&&output[10]>point[1]+100);
    float fixed[12]{};std::memcpy(fixed,output,sizeof(fixed));
    const float movedHead[3]{.5f,1.2f,.4f};
    assert(view.Apply(P::Lying,player,1,150,movedHead,neutral,read,output,tracking));
    assert(!std::memcmp(fixed,output,sizeof(fixed))); // Looking around never drags the lying observer.
    Requiem::View scaled;float half[12]{};
    assert(scaled.Apply(P::Lying,player,1,150,head,neutral,read,half,tracking,50));
    for(unsigned a=0;a<3;++a)assert(std::fabs(half[9+a]-point[a]-(fixed[9+a]-point[a])*.5f)<.001f);
    assert(view.Apply(P::Rising,player,1,200,head,neutral,read,output,tracking));
    assert(view.Apply(P::Rising,player,1,2200,head,neutral,read,output,tracking));assert(std::fabs(output[1])<.001f);
    constexpr std::uintptr_t model=0x1400000,lookup=0x1500000,bones=0x1600000;
    put(player+0x6C,model);put(model+0xC,lookup);put(model+0x294,bones);put(model+0x1FC,3);byte(lookup+5,2);
    HandsMath::Transform bone{{0,-1,0,0,0,1,1,0,0},{0,170,0}};put(bones+2*sizeof(bone),bone);
    float eye[12]{};assert(Requiem::Eye(player,read,eye,eye+9));assert(eye[1]==1&&eye[10]==190);
    view.Reset();assert(view.Apply(P::Lying,player,2,300,head,neutral,read,output,tracking));assert(output[1]<0);
    assert(view.Apply(P::Rising,player,2,350,head,neutral,read,output,tracking));
    assert(!std::memcmp(output,eye,sizeof(eye))); // Wake returns to the real native eye, not the side observer.
    assert(!Requiem::HidePrimitive(P::Lying,1,true)&&!Requiem::HidePrimitive(P::Lying,0,false));
    assert(Requiem::HidePrimitive(P::Lying,0,true)&&Requiem::HidePrimitive(P::Rising,1,true));
    bone.rotation[0]=9;put(bones+2*sizeof(bone),bone);assert(!Requiem::Eye(player,read,eye,eye+9));
    assert(!view.Apply(P::None,player,2,400,head,neutral,read,output,tracking)&&!view.player);
    std::puts("Requiem: verified M13 phases, native wake, fixed stereo side observer, scale, body visibility and first-person rise PASS");
}
