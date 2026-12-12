#pragma once
#include "weapon_grip_profile.hpp"

namespace WeaponGrip {
// Inverse of Wrist: record a physical wrist in the frozen weapon frame.
// Only the selected visual pose changes; interaction sockets and the other hand stay fixed.
inline bool Capture(Profile& profile,int socket,int hand,const Frame& weapon,
                    const HandsMath::Transform& wrist,float units) {
    if(socket<0||socket>1||hand<0||hand>1||!std::isfinite(units)||units<=0||
       !HandsMath::Detail::Finite(weapon.origin,3)||!HandsMath::Detail::Orthonormal(weapon.basis,false)||
       !HandsMath::Detail::ValidTransform(wrist,false))return false;
    float axes[9]{};HandsMath::Transform base{};if(!HandsMath::ControllerGripAxes(hand,axes)||!NativeWrist(axes,weapon,base))return false;
    Profile next=profile;auto& point=next.sockets[socket];auto& pose=point.hands[hand];
    float delta[3]{};for(int a=0;a<3;++a)delta[a]=(wrist.position[a]-weapon.origin[a])/units;
    float local[3]{};Local(weapon,delta,local);
    for(int a=0;a<3;++a)pose.offset[a]=local[a]-point.position[a];
    float rotation[3][3]{};
    for(int row=0;row<3;++row){float n[3]{},v[3]{};Local(weapon,base.rotation+row*3,n);Local(weapon,wrist.rotation+row*3,v);
        for(int a=0;a<3;++a)for(int b=0;b<3;++b)rotation[a][b]+=v[a]*n[b];}
    constexpr float degrees=57.29577951308232f;
    const float horizontal=std::hypot(rotation[0][0],rotation[1][0]);
    const float y=std::atan2(-rotation[2][0],horizontal);
    pose.angles[1]=y*degrees;
    if(horizontal>.00001f){pose.angles[0]=std::atan2(rotation[2][1],rotation[2][2])*degrees;pose.angles[2]=std::atan2(rotation[1][0],rotation[0][0])*degrees;}
    else {pose.angles[0]=std::atan2(-rotation[1][2],rotation[1][1])*degrees;pose.angles[2]=0;}
    next.enabled=1;if(!Valid(next))return false;
    profile=next;return true;
}
}
