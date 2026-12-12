#pragma once
#include "weapon_parts.hpp"

namespace CylinderRounds {
// The shipped Snubby rig keeps bullet_01 after bullet_06 in the bone table.
// Use the authored chamber suffix, never the arbitrary bone index or the
// bullets group (hiding that group would also hide every inserted round).
template<class Read>bool Slots(const WeaponParts::Model& part,unsigned capacity,Read read,unsigned (&bones)[30]){
    if(!part.cylinder||part.count>31||!capacity||capacity>30)return false;
    unsigned slots=0;
    for(unsigned i=1;i<part.count;++i){WeaponParts::Definition d{};
        if(!read(part.definitions+i*64,d)||!std::memchr(d.name,0,sizeof(d.name)))return false;
        constexpr char prefix[]="w_bone_bullet_";
        if(std::strncmp(d.name,prefix,sizeof(prefix)-1))continue;
        unsigned slot=0;const char* digit=d.name+sizeof(prefix)-1;
        if(!*digit)return false;
        for(;*digit;++digit){if(*digit<'0'||*digit>'9'||slot>30)return false;slot=slot*10+unsigned(*digit-'0');}
        if(!slot||slot>capacity||(slots&(1u<<(slot-1))))return false;
        unsigned parent=i,depth=0;
        for(;depth<part.count&&parent!=part.cylinder;++depth){WeaponParts::Definition ancestor{};
            if(parent>=part.count||!read(part.definitions+parent*64,ancestor)||ancestor.parent==parent)return false;parent=ancestor.parent;}
        if(parent!=part.cylinder)return false;
        slots|=1u<<(slot-1);bones[slot-1]=i;
    }
    return slots==((1u<<capacity)-1u);
}
template<class Read>bool Mask(const WeaponParts::Model& part,unsigned capacity,unsigned loaded,Read read,unsigned& hidden){
    unsigned bones[30]{};
    if(loaded>capacity||!Slots(part,capacity,read,bones))return false;
    unsigned result=0;
    for(unsigned i=loaded;i<capacity;++i)result|=1u<<bones[i];
    hidden=result;return true;
}

struct Identity {std::uintptr_t scene=0,weapon=0,ground=0;unsigned ref=0;
    bool operator==(const Identity& other)const{return scene==other.scene&&weapon==other.weapon&&ground==other.ground&&ref==other.ref;}};
// Native HideBone is changed only on the player update thread. Exact scene,
// REF, object and ground validation belongs to the adapter's Live callback.
struct Cache {
    Identity owner{};unsigned hidden=0,count=0;
    template<class Live,class Hide>void Reset(Live live,Hide hide){
        if(hidden&&live(owner,count))for(unsigned i=1;i<count;++i)if(hidden&(1u<<i))hide(owner.ground,i,false);
        *this={};
    }
    template<class Live,class Hide>void Apply(Identity id,unsigned bones,unsigned mask,Live live,Hide hide){
        if(!(owner==id)||count!=bones)Reset(live,hide);
        if(bones>31||!live(id,bones))return;
        const unsigned changed=hidden^mask;
        for(unsigned i=1;i<bones;++i)if(changed&(1u<<i))hide(id.ground,i,(mask&(1u<<i))!=0);
        owner=id;count=bones;hidden=mask;
    }
};
}
