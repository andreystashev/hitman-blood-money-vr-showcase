#pragma once
#include "hands_math.hpp"
#include "../../src/hand_palm.hpp"
#include "../../interaction/src/interaction_math.hpp"
#include <cmath>
namespace HandsHostagePose {
// Use the same palm centre as a corpse grip. The native actor basis is
// back/up/left. Put the palm down over the collar with the fingers
// pointing toward the captive and a slight inward angle at either shoulder.
inline bool Grip(const float basis[9],const float point[3],unsigned hand,float units,HandsMath::Transform& out,float wristYaw=0){
    if(hand>1||!std::isfinite(units)||units<=0||!HandsMath::Detail::Finite(point,3)||
       !HandsMath::Detail::Orthonormal(basis,false))return false;
    const float heading=(hand?.14f:-.14f)-std::clamp(wristYaw*.58f,-.32f,.32f);
    const float intoCenter=std::sin(heading),toward=std::cos(heading);
    HandsMath::Transform wrist{};
    auto* normal=wrist.rotation;
    auto* across=wrist.rotation+3;
    auto* fingers=wrist.rotation+6;
    for(unsigned a=0;a<3;++a){
        normal[a]=-basis[3+a];
        fingers[a]=-toward*basis[a]+intoCenter*basis[6+a];
    }
    // Wrist local +Y is normal × fingers in Glacier's reflected basis.
    for(unsigned a=0;a<3;++a){
        const unsigned next=(a+1)%3,other=(a+2)%3;
        across[a]=normal[next]*fingers[other]-normal[other]*fingers[next];
    }
    struct Offset {float xyz[3];};
    const float zero[3]{};
    const auto offset=HandPalm::Center<Offset>(wrist.rotation,zero);
    for(unsigned a=0;a<3;++a)wrist.position[a]=point[a]-offset.xyz[a]*units;
    if(!HandsMath::Detail::ValidTransform(wrist,false))return false;
    out=wrist;return true;
}
// Keep the contact on or behind the animated back. A raised controller
// can slide along it a little, and pulling away adds clearance at the wrist.
inline void AdjustContact(const float basis[9],const HandsMath::Transform& tracked,float units,float point[3]){
    using namespace InteractionMath;
    using namespace Detail;
    const float origin[3]{};
    const auto offset=HandPalm::Center<Vec3>(tracked.rotation,origin);
    const auto delta=Sub(Add(Vof(Read3(tracked.position)),Scale(Vof(offset),units)),Vof(Read3(point)));
    const auto back=Vof(Read3(basis)),up=Vof(Read3(basis+3)),side=Vof(Read3(basis+6));
    const auto normal=std::clamp(Dot(delta,back)*.2,0.,.035*units);
    const auto rise=std::clamp(Dot(delta,up)*.25,-.025*units,.04*units);
    Vec3 adjusted{};
    const auto slide=std::clamp(Dot(delta,side)*.30,-.045*units,.045*units);
    const auto offsetAlongBack=Add(Scale(up,rise),Scale(side,slide));
    if(Float(Add(Vof(Read3(point)),Add(Scale(back,normal),offsetAlongBack)),adjusted))Write3(adjusted,point);
}

inline HandsMath::Transform Approach(const HandsMath::Transform& tracked,const HandsMath::Transform& contact,
                                     unsigned elapsedMs){
    constexpr unsigned durationMs=210;
    if(elapsedMs>=durationMs||!HandsMath::Detail::ValidTransform(tracked,false))return contact;
    if(!elapsedMs)return tracked;
    const double t=double(elapsedMs)/durationMs;
    const double weight=t*t*(3-2*t);
    using namespace InteractionMath;
    using namespace Detail;
    const double sign=HandsMath::Detail::Determinant(contact.rotation)<0?-1.:1.;
    const auto axis=[](const auto& pose,int row){return Vof(Read3(pose.rotation+3*row));};
    Q start{},end{};
    HandsMath::Transform result=contact;
    if(HandsMath::Detail::Determinant(tracked.rotation)*sign>0&&
       FrameRotation(Scale(axis(tracked,0),sign),axis(tracked,1),axis(tracked,2),start)&&
       FrameRotation(Scale(axis(contact,0),sign),axis(contact,1),axis(contact,2),end)){
        const auto turn=Slerp(start,end,weight);
        const V rows[]{Scale(Rotate(turn,{1,0,0}),sign),Rotate(turn,{0,1,0}),Rotate(turn,{0,0,1})};
        for(unsigned row=0;row<3;++row){
            Vec3 value{};
            if(Float(rows[row],value))Write3(value,result.rotation+row*3);
        }
    }
    for(unsigned a=0;a<3;++a)
        result.position[a]=tracked.position[a]+(contact.position[a]-tracked.position[a])*float(weight);
    return result;
}

}
