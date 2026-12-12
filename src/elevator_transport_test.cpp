#include "elevator_transport.hpp"
#include "../interaction/src/throw_motion.hpp"
#include <cassert>
#include <cstdio>
#include <map>
namespace {
std::map<std::uintptr_t,unsigned char> memory;
template<class T>void Put(std::uintptr_t at,const T& v){const auto* b=reinterpret_cast<const unsigned char*>(&v);for(unsigned i=0;i<sizeof(v);++i)memory[at+i]=b[i];}
template<class T>bool Read(std::uintptr_t at,T& v){auto* b=reinterpret_cast<unsigned char*>(&v);for(unsigned i=0;i<sizeof(v);++i){const auto it=memory.find(at+i);if(it==memory.end())return false;b[i]=it->second;}return true;}
bool Near(float a,float b){return std::fabs(a-b)<.0001f;}
}
int main(){using namespace ElevatorTransport;
    const std::uintptr_t actor=0x1000,car=0x3000,geometry=0x4000,parent=0x5000;
    const float basis[]{0,0,1,0,1,0,1,0,0},position[]{10,20,30},translation[]{0,50,0};
    Put(actor+0x1374,7u);Put(actor+0xB40,7u);Put(actor+0xB20,0u);Put(car+4,geometry);
    Put(geometry,basis);Put(geometry+0x24,position);Put(geometry+0x50,parent);Put(parent,basis);Put(parent+0x24,translation);Put(parent+0x50,std::uintptr_t(0));
    const auto read=[](auto at,auto& v){return Read(at,v);};const auto resolve=[&](unsigned ref){return ref==7?car:0;};Carrier found{};
    assert(Hero(actor,read,resolve,found)&&found.ref==7&&found.position[1]==70);
    assert(Actor(actor,read,resolve,found));Put(geometry+0x50,geometry);assert(!Hero(actor,read,resolve,found));Put(geometry+0x50,parent);
    for(float direction:{-1.f,1.f})for(bool attached:{false,true}){
        const Carrier release{7,car,{0,100,0}},stopped{7,car,{0,90,0}};float actual[3]{};
        assert(Displacement(release,stopped,actual)&&actual[1]==-10);
        assert(Displacement(release,stopped,actual)&&actual[1]==-10); // Deferred release after a stop never extrapolates below the car.
        assert(!Displacement(release,{8,car,{0,90,0}},actual));
        Motion carrier;ThrowMotion::History hand;
        for(unsigned i=0;i<8;++i){Carrier pose{7,car,{0,direction*float(i)*2,0}};carrier.Update(pose,1+i*.02,100);
            float world[]{0,1.5f+pose.position[1]/100,0};carrier.Relative(world,100);hand.Add(1+i*.02,{world[0],world[1],world[2]});}
        assert(Near(carrier.velocity[1],direction));const auto relative=hand.Velocity(1.14,.12f,14,2.2f,.10);
        assert(ThrowMotion::GentleRelease(relative));const auto drop=ThrowMotion::CarrierVelocity(relative,{0,carrier.velocity[1],0},attached);
        assert(Near(drop.y,attached?0:direction)); // No gain, minimum-speed test or upward assist on the carrier.
        const auto toss=ThrowMotion::Assist({0,2.2f,0},1.05f,14);
        const auto impulse=ThrowMotion::CarrierVelocity(toss,{0,carrier.velocity[1],0},attached);
        assert(Near(impulse.y,2.31f+(attached?0:direction)));
        Carrier teleported{7,car,{0,10000,0}};carrier.Update(teleported,1.16,100);assert(!carrier.velocity[1]);
        carrier.Update({8,car,{0,0,0}},1.18,100);assert(!carrier.velocity[1]);carrier.Update({},1.2,100);assert(!carrier.ready);
    }
    std::puts("Elevator transport: exact native carrier, parent/cycle checks, upward/downward drop and throw invariance, no double inheritance, scene/teleport reset PASS");
}
