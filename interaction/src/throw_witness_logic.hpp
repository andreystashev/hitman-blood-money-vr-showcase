#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <cmath>
namespace ThrowWitnessLogic {
constexpr std::size_t Capacity=64;
// Native observer range and half-angle cosines, applied to a world point.
// The local frame uses native forward and world up (upright NPC vision).
inline bool InView(const float eye[3],const float forward[3],const float point[3],float range,float horizontal,float vertical){
    if(!std::isfinite(range)||range<=0||!std::isfinite(horizontal)||horizontal< -1||horizontal>1||
       !std::isfinite(vertical)||vertical< -1||vertical>1)return false;
    float distance2=0,norm2=0,d[3]{};
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(eye[i])||!std::isfinite(forward[i])||!std::isfinite(point[i]))return false;
        d[i]=point[i]-eye[i];distance2+=d[i]*d[i];norm2+=forward[i]*forward[i];
    }
    if(!std::isfinite(distance2)||!std::isfinite(norm2)||norm2<.01f||distance2<.01f||distance2>range*range)return false;
    const float n=std::sqrt(norm2),distance=std::sqrt(distance2);
    float f[3]{forward[0]/n,forward[1]/n,forward[2]/n};
    const float z=d[0]*f[0]+d[1]*f[1]+d[2]*f[2];
    const float flat=std::hypot(f[0],f[2]);
    // Native vertical cosine 1 selects its spherical cone branch.
    if(vertical>.9999f||flat<.001f)return z/distance>=horizontal;
    const float x=(d[0]*f[2]-d[2]*f[0])/flat;
    const float y=(-d[0]*f[0]*f[1]+d[1]*flat*flat-d[2]*f[2]*f[1])/flat;
    const float h=std::hypot(x,z),v=std::hypot(y,z);
    return h>.001f&&v>.001f&&z/h>=horizontal&&z/v>=vertical;
}
struct Observer {unsigned ref=0;std::uintptr_t object=0;};
struct Ticket {
    std::uintptr_t scene=0;unsigned source=0,item=0,tick=0;bool consumed=false;
    std::array<Observer,Capacity> observers{};std::size_t count=0;
    void Add(Observer o){
        if(!o.ref||!o.object||o.ref==source)return;
        for(std::size_t i=0;i<count;++i)if(observers[i].ref==o.ref)return;
        if(count<Capacity)observers[count++]=o;
    }
    std::size_t Confirm(std::uintptr_t current,unsigned now,unsigned victim,bool alive,
                        const Observer* impact,std::size_t n,Observer* out){
        if(consumed)return 0;consumed=true;
        if(!scene||scene!=current||!source||!item||!alive||!victim||victim==source||
           now-tick>15000||!impact||!out||n>Capacity)return 0;
        std::size_t found=0;
        for(std::size_t i=0;i<count;++i){const auto o=observers[i];if(o.ref==victim)continue;
            for(std::size_t j=0;j<n;++j)if(impact[j].ref==o.ref&&impact[j].object==o.object){out[found++]=o;break;}}
        return found;
    }
};
// Alllevels_Perceptionconverter's interpreted perception event 91F. The
// native script promotes a recognized hero (kind2) to hostile (kind1) at
// priority4; reason7 is its witnessed attack branch, not reason26 ThrowItem.
struct Perception {
    unsigned kind=1;float distance=0,position[3]{};unsigned subject=0,priority=4,disguise=0;
    float seconds=0;unsigned reason=7;
};
static_assert(sizeof(Perception)==0x28&&offsetof(Perception,subject)==0x14&&offsetof(Perception,reason)==0x24);
}
