#include "immersive_tool_logic.hpp"
#include "native_tool_sound.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <array>
int main(){
    using namespace ImmersiveToolLogic;Trigger t;
    assert(!t.Update(true,47,1,9,1)); // No discharge from a held trigger on pickup.
    assert(!t.Update(true,47,1,9,0));assert(t.Update(true,47,1,9,.8f));
    for(unsigned i=0;i<100;++i)assert(t.Update(true,47,1,9,.55f));
    assert(!t.Update(true,47,1,9,.3f));assert(!t.Update(true,47,1,9,.55f));
    assert(t.Update(true,47,1,9,1));assert(!t.Update(false,47,1,9,1));
    assert(!t.Update(true,47,1,9,1));assert(!t.Update(true,47,1,9,0));
    assert(!t.Update(true,47,2,9,1));assert(!t.Update(true,47,2,10,1));
    assert(!t.Update(true,47,2,10,std::numeric_limits<float>::quiet_NaN()));
    assert(WireReady(true,true,true,true,true,.3f));
    assert(!WireReady(true,false,true,true,true,.3f));assert(!WireReady(true,true,false,true,true,.3f));
    assert(!WireReady(true,true,true,true,false,.3f));assert(!WireReady(true,true,true,true,true,3));
    assert(!WireReady(true,true,true,true,true,0));
    WireVisual visual;unsigned on=0,off=0;
    const auto send=[&](unsigned ref,std::uintptr_t object,bool active){assert(ref==10&&object==100);active?++on:++off;return true;};
    visual.Tick(47,1,10,100,true,true,send);visual.Tick(47,1,10,100,true,true,send);assert(on==1&&!off);
    visual.Tick(47,1,10,100,false,false,send);assert(!off); // Never send during unsafe native animation/menu.
    visual.Tick(47,1,10,100,false,true,send);assert(off==1&&!visual.ref);
    visual.Tick(47,1,10,100,true,true,send);visual.Tick(47,2,0,0,false,true,send);assert(on==2&&off==1&&!visual.ref);
    visual.Tick(47,2,10,100,true,true,send);
    visual.Tick(47,2,10,100,false,true,[](unsigned,std::uintptr_t,bool){return false;});
    assert(visual.ref==10); // A rejected deactivation must be retried, not forgotten.
    visual.Tick(47,2,10,100,false,true,send);assert(!visual.ref&&off==2);
    std::array<unsigned char,512> bank{};
    const auto put=[&](unsigned at,std::uint32_t value){std::memcpy(bank.data()+at,&value,4);};
    const char* key="audio:stungun/electric#set";std::memcpy(bank.data()+300,key,std::strlen(key)+1);
    put(32,2);put(40,300);put(52,80);put(56,0x00010001);put(80,100);
    put(100,1);put(120,160);put(160,4);
    assert(NativeToolSound::FindSet(bank.data(),bank.size(),key)==32);
    assert(!NativeToolSound::FindSet(bank.data(),bank.size(),"audio:missing#set"));
    put(120,510);assert(!NativeToolSound::FindSet(bank.data(),bank.size(),key));
    put(120,160);put(160,3);assert(!NativeToolSound::FindSet(bank.data(),bank.size(),key));
    put(160,4);put(56,0x00010002);assert(!NativeToolSound::FindSet(bank.data(),bank.size(),key));
    assert(!NativeToolSound::FindSet(bank.data(),40,key));
    std::puts("Immersive tools: held discharge, rearm, lifecycle/tracking gates, two-hand wire PASS");
}
