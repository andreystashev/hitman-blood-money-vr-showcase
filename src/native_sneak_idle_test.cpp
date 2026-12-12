#include "native_sneak_idle.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
#include <initializer_list>
int main() {
    constexpr std::uintptr_t exe=0x400000,player=0x100000,caller=exe+NativeSneakIdle::IdleCallerRva;
    const auto query=[&](bool native=false,bool active=true,bool crouched=true,bool gameplay=true,bool idle=true,
                         std::uintptr_t actor=player,std::uintptr_t site=caller,bool forced=true) {
        return NativeSneakIdle::Query(native,active,crouched,gameplay,idle,exe,player,actor,site,forced);
    };
    assert(query()); // Native selector chooses the existing sneak idle resource.
    using namespace NativeSneakIdle;
    HeightZones zones;
    assert(zones.Tick(1.5f,true)==Zone::Half);
    assert(zones.Tick(.69f,true)==Zone::Deep);
    assert(zones.Tick(.75f,true)==Zone::Deep); // Boundary hysteresis.
    assert(zones.Tick(.81f,true)==Zone::Half);
    assert(zones.Tick(.4f,false)==Zone::Native);
    assert(zones.Tick(std::numeric_limits<float>::quiet_NaN(),true)==Zone::Native);
    assert(zones.Tick(.4f,true,2)==Zone::Native);
    for(const auto site:{caller,exe+UpperCallerRva}) {
        assert(Query(false,true,true,true,true,exe,player,player,site,true,Zone::Half));
        assert(!Query(true,true,true,true,true,exe,player,player,site,true,Zone::Deep));
        assert(Query(true,true,true,true,true,exe,player,player,site,true,Zone::Native));
        assert(Query(true,true,true,true,false,exe,player,player,site,true,Zone::Deep));
    }
    assert(NativeSneakIdle::Crouching(0x820)); // Live deep crouch, previously rejected as lowered=0.
    assert(!NativeSneakIdle::Crouching(0)&&!NativeSneakIdle::Crouching(0x20));
    assert(query(false,true,NativeSneakIdle::Crouching(0x820))); // No height/calibration gate.
    assert(!query(false,false)&&!query(false,true,false)&&!query(false,true,true,false));
    assert(!query(false,true,true,true,false)); // Scripts/reload/disposal retain authored poses.
    assert(!query(false,true,true,true,true,player+4)); // NPC.
    assert(!query(false,true,true,true,true,player,caller+1)); // Other stance/collision query.
    assert(!query(false,true,true,true,true,player,caller,false));
    assert(query(true,false,false,false,false,player+4,caller+1,false)); // Preserve native true.
    std::puts("Native sneak idle: exact animation selector, physical crouch, player-only, scripts/other queries excluded PASS");
}
