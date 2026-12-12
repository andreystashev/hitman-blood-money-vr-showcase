#pragma once
#include "math.hpp"
#include <cstdint>

namespace TrackingReference {
// Both postures map the calibrated physical eye to the character's eye.
// Keep the physical floor in tracking; never assume a 170 cm tall player.
constexpr float EyeReferenceMeters=1.70f;
inline bool Heading(const float r[9],float& yaw) {
    for(unsigned i=0;i<9;++i)if(!std::isfinite(r[i]))return false;
    // Forward projection is roll-independent. Near the vertical singularity
    // use the right axis; never reverse heading after pitching through 90 deg.
    if(r[4]>=0&&std::hypot(r[2],r[8])>.25f)yaw=std::atan2(r[2],r[8]);
    else if(std::hypot(r[0],r[6])>.25f)yaw=std::atan2(-r[6],r[0]);
    else return false;
    return true;
}
inline void Yaw(float angle,float r[9]) {
    const float c=std::cos(angle),s=std::sin(angle);
    const float value[9]={c,0,s,0,1,0,-s,0,c};std::memcpy(r,value,sizeof(value));
}
inline HeadPose Calibrate(const HeadPose& head,bool seated=false) {
    HeadPose reference=head;float yaw=0;
    reference.valid=head.valid&&Heading(&head.r[0][0],yaw);
    for(float p:head.p)reference.valid=reference.valid&&std::isfinite(p);
    (void)seated;
    reference.valid=reference.valid&&head.p[1]>=.4f&&head.p[1]<=2.5f;
    Yaw(yaw,&reference.r[0][0]);
    return reference;
}
inline void FloorAnchor(const float floor[3],float scale,float eye[3]) {
    eye[0]=floor[0];eye[2]=floor[2];
    eye[1]=floor[1]+EyeReferenceMeters*scale;
}
inline void EyeAnchor(const float floor[3],const float nativeEye[3],float scale,bool seated,float eye[3]) {
    FloorAnchor(floor,scale,eye);
    (void)seated;
    if(std::isfinite(nativeEye[1]))eye[1]=nativeEye[1];
}
// Tracking can start with the headset on a desk or in another posture. A new
// mission samples the first settled, ordinary view once. Actions/traversal and
// manual recenter afterwards must never repeatedly redefine resting height.
struct SessionReference {
    std::uintptr_t player=0,scene=0;std::uint32_t since=0;
    float candidate[3]{},yaw=0;bool pending=false,ready=false;
    bool Tick(std::uintptr_t who,std::uintptr_t level,bool ordinary,const HeadPose& head,HeadPose& reference){
        if(!who||!level)return false;
        if(player!=who||scene!=level){*this={};player=who;scene=level;}
        if(ready)return false;
        const auto calibrated=Calibrate(head);float heading=0;
        if(!ordinary||!calibrated.valid||!reference.valid||!head.tick||!Heading(&head.r[0][0],heading)){pending=false;return false;}
        float drift=0;for(unsigned a=0;a<3;++a)drift+=(head.p[a]-candidate[a])*(head.p[a]-candidate[a]);
        const float turn=std::fabs(std::atan2(std::sin(heading-yaw),std::cos(heading-yaw)));
        if(!pending||drift>.015f*.015f||turn>.035f){std::memcpy(candidate,head.p,sizeof(candidate));yaw=heading;since=head.tick;pending=true;return false;}
        if(head.tick-since<150)return false;
        ready=true;const auto oldTick=reference.tick;reference=calibrated;
        reference.tick=head.tick==oldTick?head.tick+1:head.tick;return true;
    }
};
}
