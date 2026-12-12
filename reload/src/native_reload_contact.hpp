#pragma once
#include "weapon_parts.hpp"
#include "reload_grip.hpp"

namespace NativeReloadContact {
struct Handle {ReloadLogic::Vec3 point{},pull{},up{},outward{};};

template<class Read>bool SideHandle(const WeaponParts::Model& part,Read read,const float barrel[3],
                                    bool handleAtPivot,Handle& out){
    using namespace ReloadGrip;
    using ReloadLogic::Vec3;
    if(!part.frame||!part.slide||part.frame>=part.count||part.slide>=part.count)return false;
    WeaponParts::Bone receiver{},bolt{};
    WeaponParts::Definition frame{},shape{};
    if(!read(part.rest+part.frame*sizeof(receiver),receiver)||!WeaponParts::Finite(receiver)||
       !read(part.rest+part.slide*sizeof(bolt),bolt)||!WeaponParts::Finite(bolt)||
       !read(part.definitions+part.frame*sizeof(frame),frame)||
       !read(part.definitions+part.slide*sizeof(shape),shape))return false;
    const auto forward=Unit({barrel[0],barrel[1],barrel[2]});
    const Vec3 vertical{receiver.basis[3],receiver.basis[4],receiver.basis[5]};
    const auto up=Unit(Add(vertical,Scale(forward,-Dot(vertical,forward))));
    const auto side=Unit(Cross(up,forward));
    if(Dot(side,side)<.5f||Dot(forward,forward)<.5f)return false;

    const Vec3 frameCenter=WorldPosition(receiver,{frame.center[0],frame.center[1],frame.center[2]});
    auto contact=WorldPosition(bolt,{shape.center[0],shape.center[1],shape.center[2]});
    const float fromReceiver=Dot(Add(contact,Scale(frameCenter,-1)),side);
    if(!std::isfinite(fromReceiver)||std::fabs(fromReceiver)<.25f)return false;
    const auto outward=Scale(side,fromReceiver>0?1.f:-1.f);
    float width=0;
    for(unsigned axis=0;axis<3;++axis){
        const float half=shape.size[axis];
        if(!std::isfinite(half)||half<0||half>30)return false;
        const auto* basis=bolt.basis+(2-axis)*3;
        width+=std::fabs(Dot(outward,{basis[0],basis[1],basis[2]}))*half;
    }
    if(handleAtPivot){
        // M14 and SVD include the carrier on the slide bone. The outer
        // handle is at the bolt pivot, beyond the long carrier's midpoint.
        const Vec3 pivot{bolt.position[0],bolt.position[1],bolt.position[2]};
        contact=Add(contact,Scale(forward,Dot(Add(pivot,Scale(contact,-1)),forward)));
    }
    contact=Add(contact,Add(Scale(outward,width*.8f+.3f),Scale(up,.4f)));
    if(!std::isfinite(contact.x)||!std::isfinite(contact.y)||!std::isfinite(contact.z))return false;
    out={contact,Scale(forward,-1),up,outward};
    return true;
}
template<class Read>bool TopSlide(const WeaponParts::Model& part,Read read,const float barrel[3],Handle& out){
    using namespace ReloadGrip;
    using ReloadLogic::Vec3;
    const unsigned slide=part.longSlide?part.longSlide:part.slide;
    if(!part.frame||!slide||part.frame>=part.count||slide>=part.count)return false;
    WeaponParts::Bone frame{},rest{};
    WeaponParts::Definition shape{};
    if(!read(part.rest+part.frame*sizeof(frame),frame)||!WeaponParts::Finite(frame)||
       !read(part.rest+slide*sizeof(rest),rest)||!WeaponParts::Finite(rest)||
       !read(part.definitions+slide*sizeof(shape),shape))return false;
    const auto forward=Unit({barrel[0],barrel[1],barrel[2]});
    const Vec3 vertical{frame.basis[3],frame.basis[4],frame.basis[5]};
    const auto up=Unit(Add(vertical,Scale(forward,-Dot(vertical,forward))));
    if(Dot(up,up)<.5f||Dot(forward,forward)<.5f)return false;
    float length=0,height=0;
    for(unsigned axis=0;axis<3;++axis){
        const auto* basis=rest.basis+(2-axis)*3;
        const Vec3 direction{basis[0],basis[1],basis[2]};
        const float half=shape.size[axis];
        if(!std::isfinite(half)||half<0||half>30||!std::isfinite(shape.center[axis]))return false;
        length+=std::fabs(Dot(direction,forward))*half;
        height+=std::fabs(Dot(direction,up))*half;
    }
    const auto center=WorldPosition(rest,{shape.center[0],shape.center[1],shape.center[2]});
    const auto pull=Scale(forward,-1);
    out={Add(center,Add(Scale(pull,length*.55f),Scale(up,height*.75f))),pull,up,{}};
    return true;
}

}
