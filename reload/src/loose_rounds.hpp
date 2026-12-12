#pragma once
#include "reload_logic.hpp"
#include "../../src/elevator_transport.hpp"
#include <algorithm>
#include <cmath>
namespace LooseRounds {
// Visual live rounds discarded from the chamber. World metres; no ammo refund.
struct Entry {bool live=false;ReloadLogic::Pose pose{};ReloadLogic::Vec3 velocity{};float floor=0;std::uint64_t born=0,expires=0;float spin=0,spinDelay=0;int weaponType=-1;ElevatorTransport::Support support{};};
class World {
public:
    static constexpr unsigned Capacity=16;
    Entry entries[Capacity]{};unsigned serial=0;
    ElevatorTransport::Motion carrier;
    void Clear(){for(auto& e:entries)e={};serial=0;}
    static float FlightTime(float y,float vy,float floor){
        const float height=std::max(0.f,y-floor-.005f);
        return (vy+std::sqrt(vy*vy+19.62f*height))/9.81f;
    }
    void Spawn(ReloadLogic::Pose pose,ReloadLogic::Vec3 velocity,float floor,std::uint64_t time,int weaponType=-1){
        auto& e=entries[serial++%Capacity];e={true,pose,velocity,floor,time};
        e.weaponType=weaponType;
        const float ms=FlightTime(pose.position.y,velocity.y,floor)*1000.f;
        e.expires=time+std::uint64_t(std::clamp(ms+350.f,470.f,1550.f));
        e.support.Bind(carrier);
    }
    void SpawnSpent(ReloadLogic::Pose pose,ReloadLogic::Vec3 velocity,float floor,std::uint64_t time,float spin,
                    float spinDelay=0,int weaponType=-1){
        const unsigned index=serial%Capacity;Spawn(pose,velocity,floor,time);
        auto& entry=entries[index];entry.spin=spin;entry.spinDelay=spinDelay;entry.weaponType=weaponType;
    }
    template<class Lookup>void UpdateCarriers(std::uint64_t now,Lookup lookup){
        for(auto& e:entries){if(!e.live)continue;
            if(now>=e.expires){e={};continue;}
            if(!e.support.carrier.ref)continue;float delta[3]{};
            if(e.support.Follow(double(now)*.001,lookup,delta)){
                e.pose.position.x+=delta[0];e.pose.position.y+=delta[1];e.pose.position.z+=delta[2];e.floor+=delta[1];
            }else {ReloadLogic::Pose pose{};const unsigned index=unsigned(&e-entries);Pose(index,now,pose);
                const float t=now>=e.born?float(now-e.born)*.001f:0;
                const bool resting=pose.position.y<=e.floor+.0051f;
                e.velocity={resting?0:e.velocity.x,resting?0:e.velocity.y-9.81f*t,resting?0:e.velocity.z};
                e.velocity.x+=e.support.velocity[0];e.velocity.y+=e.support.velocity[1];e.velocity.z+=e.support.velocity[2];
                e.pose=pose;e.born=now;e.spinDelay=std::max(0.f,e.spinDelay-t);e.support={};}
        }
    }
    bool Pose(unsigned i,std::uint64_t now,ReloadLogic::Pose& out)const{
        if(i>=Capacity||!entries[i].live||now>=entries[i].expires)return false;const auto& e=entries[i];out=e.pose;
        const float t=now>=e.born?float(now-e.born)/1000.f:0;
        const float landing=FlightTime(e.pose.position.y,e.velocity.y,e.floor);
        const float flight=std::min(t,landing);
        out.position.x+=e.velocity.x*flight;out.position.z+=e.velocity.z*flight;
        out.position.y=t>=landing?e.floor+.005f:std::max(e.floor+.005f,e.pose.position.y+e.velocity.y*flight-4.905f*flight*flight);
        if(e.spin!=0){
            const float angle=e.spin*std::max(0.f,flight-e.spinDelay),c=std::cos(angle),s=std::sin(angle);
            const auto f=out.forward,u=out.up;
            out.forward={f.x*c+u.x*s,f.y*c+u.y*s,f.z*c+u.z*s};
            out.up={u.x*c-f.x*s,u.y*c-f.y*s,u.z*c-f.z*s};
        }
        return true;
    }
};
}
