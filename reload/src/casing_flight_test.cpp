#include "casing_flight.hpp"
#include "reload_profiles.hpp"
#include "loose_rounds.hpp"
#include "round_visibility.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
int main(){
    const float basis[]{0,0,1,0,1,0,1,0,0};float last=0,minimum=100,maximum=0;
    LooseRounds::World world;
    for(unsigned i=1;i<=16;++i){const auto f=CasingFlight::Launch(basis,i*747796405u);
        assert(f.velocity.x>=1.35f&&f.velocity.x<=2.15f&&f.velocity.y>=.25f&&f.velocity.y<=.70f);
        assert(f.velocity.x>2.7f*std::fabs(f.velocity.z));
        if(i>1)assert(f.velocity.x!=last);last=f.velocity.x;
        ReloadLogic::Pose p;p.position={0,1.5f,0};world.SpawnSpent(p,f.velocity,0,100,f.spin);
        ReloadLogic::Pose out;assert(world.Pose(i-1,140,out)&&out.position.x>2.7f*std::fabs(out.position.z));
        assert(world.Pose(i-1,600,out));minimum=std::fmin(minimum,out.position.x);maximum=std::fmax(maximum,out.position.x);
        const float norm=out.forward.x*out.forward.x+out.forward.y*out.forward.y+out.forward.z*out.forward.z;assert(std::fabs(norm-1)<.0001f);
    }
    assert(maximum-minimum>.20f); // Stationary automatic fire cannot pile every trajectory onto one path.
    for(unsigned i=1;i<=16;++i){
        const auto rifle=CasingFlight::Launch(basis,i*747796405u,true);
        assert(rifle.velocity.x>1.34f&&rifle.velocity.z<-.9f&&rifle.velocity.y>0);
        LooseRounds::World rifleWorld;
        ReloadLogic::Pose barrel;barrel.position={0,1.5f,0};
        rifleWorld.SpawnSpent(barrel,rifle.velocity,0,100,rifle.spin,rifle.spinDelay,6);
        ReloadLogic::Pose out;
        assert(rifleWorld.Pose(0,170,out)&&out.forward.z==1.f&&out.forward.x==0);
        assert(out.position.x>.09f&&out.position.z<-.06f);
        assert(rifleWorld.Pose(0,280,out)&&out.forward.z<.98f);
    }
    const float oversized[]{4.1465f,.866f,1.f},native[]{.824f,.7135f,1.7185f};
    for(int type:{6,24,25,27}){
        const float limit=100*ReloadProfiles::AutomaticCaseLength(type);
        assert(limit>=4.f&&limit<=5.f);
        const float scale=CasingFlight::MeshScale(oversized,limit);
        assert(scale<.61f&&std::fabs(scale*2*oversized[0]-limit)<.001f);
        assert(CasingFlight::MeshScale(native,limit)==1.f);
    }
    for(int type:{7,26,29,30,32,34,35,36})
        assert(ReloadProfiles::AutomaticCaseLength(type)==0);
    // Compare the complete flight and landing in an ascending/descending car
    // with the same ejection on a stationary floor. Leaving the cabin as a
    // player must not strand the remaining cases in the shaft.
    for(float direction:{-1.f,1.f}){
        LooseRounds::World moving,stationary;ElevatorTransport::Carrier car{7,0x1234,{0,0,0}};
        moving.carrier.Update(car,.1,100);ReloadLogic::Pose p;p.position={0,1.5f,0};
        moving.SpawnSpent(p,{.3f,.5f,0},0,100,2);stationary.SpawnSpent(p,{.3f,.5f,0},0,100,2);
        moving.carrier.Reset(); // Hero has left; exact car REF remains live.
        for(unsigned ms=120;ms<=900;ms+=20){car.position[1]=direction*float(ms-100)*.1f;
            moving.UpdateCarriers(ms,[&](unsigned ref,ElevatorTransport::Carrier& out){assert(ref==7);out=car;return true;});
            ReloadLogic::Pose a{},b{};assert(moving.Pose(0,ms,a)&&stationary.Pose(0,ms,b));
            assert(std::fabs(a.position.y-car.position[1]/100-b.position.y)<.0001f);
            assert(std::fabs(a.position.x-b.position.x)<.0001f);
        }
        moving.UpdateCarriers(920,[&](unsigned,ElevatorTransport::Carrier& out){out=car;out.object++;return true;});
        assert(!moving.entries[0].support.carrier.ref&&std::isfinite(moving.entries[0].velocity.y));
        ReloadLogic::Pose expired{};
        assert(!moving.Pose(0,1800,expired)&&!stationary.Pose(0,1800,expired));
        moving.UpdateCarriers(1800,[](unsigned,ElevatorTransport::Carrier&){assert(false);return false;});
        assert(!moving.entries[0].live);
    }
    float feed[]{2,4,8},offset[]{.025f,.035f,.02f},port[3]{};CasingFlight::ReceiverPort(feed,basis,offset,100,port);
    assert(std::fabs(port[0]-4.5f)<.001f&&std::fabs(port[1]-7.5f)<.001f&&std::fabs(port[2]-10)<.001f);
    RoundVisibility::Cache cache;ReloadVisual::VisualState visual;unsigned rays=0;bool wall=true;
    const auto sample=[&](unsigned now){for(auto& b:visual.looseCasings){b.visible=true;b.center[0]=1;}
        rays=0;cache.Apply(visual,now,[](unsigned){return 100u;},[&](const float*){++rays;return !wall;});assert(rays<=4);};
    for(unsigned n=0;n<4;++n)sample(100+n*10);for(const auto& b:visual.looseCasings)assert(!b.visible);
    wall=false;for(unsigned n=0;n<4;++n)sample(200+n*10);for(const auto& b:visual.looseCasings)assert(b.visible);
    wall=true;for(unsigned n=0;n<4;++n)sample(300+n*10);for(const auto& b:visual.looseCasings)assert(!b.visible);
    std::puts("Casing flight, spin, receiver port independent of charging handle, occlusion and bounded ray budget PASS");
}
