#pragma once
#include "reload_logic.hpp"
#include "../../src/interaction_focus.hpp"
#include "../../src/elevator_transport.hpp"
#include <cmath>
#include <algorithm>

namespace PhysicalCartridges {
using ReloadLogic::Pose;
using ReloadLogic::Vec3;
// Native reserve is debited when a round enters the hand. Revolver rounds
// keep their ammo template so they can return even after a weapon switch.
struct Entry {
    bool live=false,held=false,resting=false;
    int type=-1,rounds=1;
    Pose pose{};
    Vec3 velocity{};
    std::uint64_t tick=0;
    ElevatorTransport::Support support{};
    std::uint32_t returnAmmo=0;
    std::uint64_t returnAt=0;
    bool Visible(std::uint64_t now)const{return live&&(!returnAt||now<returnAt);}
};
struct World {
    static constexpr unsigned Capacity=48;
    Entry entries[Capacity]{};
    ElevatorTransport::Motion carrier;
    std::uintptr_t player=0,scene=0;
    std::uint64_t returnRetry=0;
    struct Pending {std::uint64_t id=0;int slot=-1;Entry next{};bool remove=false;} pending;
    void Reset(std::uintptr_t who,std::uintptr_t level){if(player!=who||scene!=level){*this={};player=who;scene=level;}}
    int Held()const{for(unsigned i=0;i<Capacity;++i)if(entries[i].live&&entries[i].held)return int(i);return -1;}
    int Free()const{for(unsigned i=0;i<Capacity;++i)if(!entries[i].live)return int(i);return -1;}
    void MoveHeld(Pose pose){const int i=Held();if(i>=0)entries[i].pose=pose;}
    void Drop(Entry& entry,std::uint64_t now)const{
        entry.held=false;entry.tick=now;entry.velocity={0,-.05f,0};entry.support.Bind(carrier);
        if(entry.returnAmmo)entry.returnAt=now+1400;
    }
    void LeaveWeapon(std::uint64_t now){const int i=Held();if(i>=0)Drop(entries[i],now);}
    int Nearest(int type,Vec3 hand,Vec3 aim,float reach=2.f)const{
        int best=-1;float score=1e30f;
        for(unsigned i=0;i<Capacity;++i){const auto& e=entries[i];if(!e.live||e.held||e.returnAmmo||e.type!=type)continue;
            const float s=InteractionFocus::AmmoScore(hand,aim,e.pose.position,reach);
            if(s>=0&&s<score){score=s;best=int(i);}}
        return best;
    }
    bool Prepare(int type,const ReloadLogic::Output& before,const ReloadLogic::Output& after,
                 const ReloadLogic::Input& input,std::uint32_t returnAmmo=0){
        const auto& cmd=after.command;if(!cmd.valid)return true;if(pending.id)return pending.id==cmd.id;
        Pending next;next.id=cmd.id;
        if(!before.holdingMagazine&&after.holdingMagazine){
            if(cmd.worldMagazine){const unsigned i=cmd.worldMagazine-1;
                if(i>=Capacity||!entries[i].live||entries[i].held||entries[i].returnAmmo||entries[i].type!=type||
                   entries[i].rounds!=after.heldMagRounds||cmd.worldDelta)return false;
                next.slot=int(i);next.next=entries[i];
            }else {
                const int rounds=after.heldMagRounds;
                if(rounds<1||rounds>2||cmd.worldDelta!=rounds||(next.slot=Free())<0||
                   (after.mechanism==ReloadLogic::Mechanism::Revolver&&!returnAmmo))return false;
                next.next.live=true;next.next.type=type;next.next.rounds=rounds;
                next.next.returnAmmo=returnAmmo;
            }
            next.next.held=true;next.next.resting=false;next.next.pose=after.magazineTip;next.next.tick=input.timeMs;next.next.support={};
        }else if(before.holdingMagazine&&(!after.holdingMagazine||cmd.worldDelta)){
            next.slot=Held();if(next.slot<0||entries[next.slot].type!=type)return false;
            next.next=entries[next.slot];
            if(cmd.worldDelta>0||cmd.worldDelta< -next.next.rounds)return false;
            next.next.rounds+=cmd.worldDelta;next.remove=next.next.rounds==0;
            if(after.holdingMagazine&&(next.remove||next.next.rounds!=after.heldMagRounds))return false;
            next.next.held=after.holdingMagazine;next.next.tick=input.timeMs;
            if(next.next.held||!next.next.returnAmmo)next.next.pose=after.magazineTip;
            if(!next.next.held&&!next.remove)Drop(next.next,input.timeMs);
        }else if(cmd.ejectedRounds){
            // The chamber debit is final. Its visual goes through the
            // transient ejection path and never reserves a physical slot.
            if(cmd.ejectedRounds!=1||cmd.worldDelta!=1)return false;
        }else if(cmd.worldDelta)return false;
        pending=next;return true;
    }
    void Commit(std::uint64_t id,bool applied){if(pending.id!=id)return;const auto p=pending;pending={};
        if(applied&&p.slot>=0)entries[p.slot]=p.remove?Entry{}:p.next;
    }
    template<class Credit>void Recycle(std::uint64_t now,Credit credit){
        if(now<returnRetry)return;
        for(auto& e:entries){
            if(!e.returnAt||now<e.returnAt)continue;
            if(credit(e.returnAmmo,e.rounds))e={};
            else returnRetry=now+250;
        }
    }
    template<class Lookup>void UpdateCarriers(std::uint64_t now,Lookup lookup){
        for(auto& e:entries){if(!e.Visible(now)||e.held||!e.support.carrier.ref)continue;float delta[3]{};
            if(e.support.Follow(double(now)*.001,lookup,delta)){
                e.pose.position.x+=delta[0];e.pose.position.y+=delta[1];e.pose.position.z+=delta[2];
            }else {e.velocity.x+=e.support.velocity[0];e.velocity.y+=e.support.velocity[1];e.velocity.z+=e.support.velocity[2];
                e.resting=false;e.support={};}
        }
    }
    template<class Clear>void Advance(std::uint64_t now,Clear clear){
        for(auto& e:entries){if(!e.Visible(now)||e.held||e.resting)continue;
            const float dt=now>=e.tick?std::min(.05f,float(now-e.tick)*.001f):0;e.tick=now;if(dt<=0)continue;
            const auto from=e.pose.position;Vec3 to{from.x+e.velocity.x*dt,from.y+e.velocity.y*dt-.5f*9.81f*dt*dt,from.z+e.velocity.z*dt};
            if(clear(from,to)){e.pose.position=to;e.velocity.y-=9.81f*dt;}
            else {float lo=0,hi=1;for(unsigned n=0;n<6;++n){const float t=(lo+hi)*.5f;
                    const Vec3 p{from.x+(to.x-from.x)*t,from.y+(to.y-from.y)*t,from.z+(to.z-from.z)*t};
                    if(clear(from,p))lo=t;else hi=t;}
                e.pose.position={from.x+(to.x-from.x)*lo,from.y+(to.y-from.y)*lo+.005f,from.z+(to.z-from.z)*lo};
                e.velocity={};e.resting=true;
                if(e.returnAt)e.returnAt=std::min(e.returnAt,now+250);
            }
        }
    }
};
}
