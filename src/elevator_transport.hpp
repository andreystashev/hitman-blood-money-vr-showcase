#pragma once
#include <cstdint>
#include <cmath>
#include <cstring>
#include "../interaction/src/throw_motion.hpp"
// Supported EXE: 5F2580 stores the hero's exact elevator REF at +1374;
// 63B120/63E1C0 store an NPC's elevator at B20/B40. These are carrier
// identities, not guesses based on the head's vertical speed or proximity.
namespace ElevatorTransport {
struct Carrier {std::uint32_t ref=0;std::uintptr_t object=0;float position[3]{};};
inline bool Finite(const float p[3]){for(unsigned a=0;a<3;++a)if(!std::isfinite(p[a])||std::fabs(p[a])>1e7f)return false;return true;}
inline bool Displacement(const Carrier& start,const Carrier& now,float out[3]){
    if(!start.ref||start.ref!=now.ref||start.object!=now.object||!Finite(start.position)||!Finite(now.position))return false;
    for(unsigned a=0;a<3;++a)out[a]=now.position[a]-start.position[a];return true;
}
template<class Read> bool World(std::uintptr_t object,Read read,float out[3]){
    std::uintptr_t geometry=0,seen[32]{};unsigned count=0;float position[3]{};
    if(!object||!read(object+4,geometry)||!geometry)return false;
    while(geometry){if(count==32)return false;for(unsigned i=0;i<count;++i)if(seen[i]==geometry)return false;seen[count++]=geometry;
        float basis[9]{},translation[3]{},next[3]{};std::uintptr_t parent=0;
        if(!read(geometry,basis)||!read(geometry+0x24,translation)||!read(geometry+0x50,parent))return false;
        for(unsigned a=0;a<3;++a)next[a]=position[0]*basis[6+a]+position[1]*basis[3+a]+position[2]*basis[a]+translation[a];
        if(!Finite(next))return false;std::memcpy(position,next,sizeof(position));geometry=parent;
    }
    std::memcpy(out,position,sizeof(position));return true;
}
template<class Read,class Resolve> bool FromRef(unsigned ref,Read read,Resolve resolve,Carrier& out){
    out={};const auto object=ref?resolve(ref):0;if(!object||!World(object,read,out.position))return false;
    out.ref=ref;out.object=object;return true;
}
template<class Read,class Resolve> bool Hero(std::uintptr_t player,Read read,Resolve resolve,Carrier& out){
    unsigned ref=0;out={};return player&&read(player+0x1374,ref)&&FromRef(ref,read,resolve,out);
}
template<class Read,class Resolve> bool Actor(std::uintptr_t actor,Read read,Resolve resolve,Carrier& out){
    unsigned contact=0,attached=0;out={};
    if(!read(actor+0xB40,contact)||!read(actor+0xB20,attached))return false;
    return FromRef(contact?contact:attached,read,resolve,out);
}
// World positions in game units. Keep only a bounded translation velocity;
// a new REF, pause/teleport or scene change never contributes an impulse.
struct Motion {
    Carrier previous{};double time=0;float velocity[3]{},units=100;bool ready=false;ThrowMotion::History history;
    void Reset(){*this={};}
    void Update(const Carrier& now,double tick,float units){
        float next[3]{};
        if(!ready||!now.ref||now.ref!=previous.ref||now.object!=previous.object||units!=this->units)history.Reset();
        const bool valid=now.ref&&now.object&&Finite(now.position)&&std::isfinite(units)&&units>0;
        if(valid){history.Add(tick,{now.position[0]/units,now.position[1]/units,now.position[2]/units});
            const auto speed=history.Velocity(tick,0,10,1,.10);next[0]=speed.x;next[1]=speed.y;next[2]=speed.z;}
        else history.Reset();
        if(std::isfinite(units)&&units>0)this->units=units;
        previous=now;time=tick;ready=valid;std::memcpy(velocity,next,sizeof(next));
    }
    void Relative(float point[3],float units)const{if(ready)for(unsigned a=0;a<3;++a)point[a]-=previous.position[a]/units;}
    bool Same(const Motion& other)const{return previous.ref==other.previous.ref&&previous.object==other.previous.object;}
};
// One writer on each DLL's game thread. Consumers on rendering threads use
// the copied UI snapshot rather than touching this state.
inline Motion current;
// Visual ammunition has no native rigid body to transport it. Keep the exact
// carrier REF independently of the hero, so it also follows after he steps out.
// The caller resolves each distinct REF once per frame. A vanished/reused REF
// detaches with its last finite velocity, never with a teleport impulse.
struct Support {
    Carrier carrier{};float units=100,velocity[3]{};double time=0;
    void Bind(const Motion& motion){*this={};if(!motion.ready)return;
        carrier=motion.previous;units=motion.units;time=motion.time;std::memcpy(velocity,motion.velocity,sizeof(velocity));}
    template<class Lookup>bool Follow(double now,Lookup lookup,float delta[3]){
        std::memset(delta,0,3*sizeof(float));if(!carrier.ref)return false;
        Carrier next{};if(!lookup(carrier.ref,next)||next.object!=carrier.object||!Finite(next.position))return false;
        const double dt=now-time;
        for(unsigned a=0;a<3;++a){delta[a]=(next.position[a]-carrier.position[a])/units;
            if(!std::isfinite(delta[a])||std::fabs(delta[a])>5.f){std::memset(delta,0,3*sizeof(float));return false;}}
        if(dt>.001&&dt<=.2)for(unsigned a=0;a<3;++a)velocity[a]=std::fmax(-10.f,std::fmin(10.f,delta[a]/float(dt)));
        carrier=next;time=now;return true;
    }
};
}
