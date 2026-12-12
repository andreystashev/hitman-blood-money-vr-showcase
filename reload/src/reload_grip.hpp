#pragma once
#include "reload_logic.hpp"
#include "../../src/hand_palm.hpp"
#include <algorithm>
#include <cmath>
namespace ReloadGrip {
using ReloadLogic::Vec3; using ReloadLogic::Pose;
inline Vec3 Add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec3 Scale(Vec3 a,float k){return {a.x*k,a.y*k,a.z*k};}
inline float Dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec3 Cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec3 Unit(Vec3 a){const float n=std::sqrt(Dot(a,a));return n>.00001f?Scale(a,1/n):Vec3{};}
// Use the authored stroke or clip shaft when it actually follows the
// pistol's raked grip. Some neutral clip bones have no rake at all.
inline Vec3 PistolFeed(Vec3 up,Vec3 barrel,Vec3 stroke={},Vec3 shaft={}){
    up=Unit(up);
    const auto forward=Unit(Add(barrel,Scale(up,-Dot(up,barrel))));
    if(Dot(forward,forward)<.5f)return up;
    for(const auto source:{stroke,shaft}){
        const auto axis=Unit(source);
        const float rise=Dot(axis,up),rake=Dot(axis,forward);
        if(rise>.82f&&std::fabs(rake)>.12f&&
           std::fabs(Dot(axis,Cross(up,forward)))<=.10f)
            return Unit(Add(Scale(up,rise),Scale(forward,rake)));
    }
    // Retail pistol grip rake for rigs without a usable stock stroke.
    return Unit(Add(up,Scale(forward,.28f)));
}
template<class Transform>Transform RelativeTo(const Transform& frame,const Transform& world){
    Transform out{};out.valid=frame.valid&&world.valid;
    for(unsigned axis=0;axis<3;++axis){
        const auto* basis=frame.basis+(2-axis)*3;
        for(unsigned a=0;a<3;++a){
            out.position[axis]+=(world.position[a]-frame.position[a])*basis[a];
            for(unsigned row=0;row<3;++row)out.basis[row*3+axis]+=world.basis[row*3+a]*basis[a];
        }
    }
    return out;
}
template<class Transform>Transform InFrame(const Transform& frame,const Transform& local){
    Transform out{};out.valid=frame.valid&&local.valid;
    for(unsigned a=0;a<3;++a){
        out.position[a]=frame.position[a];
        for(unsigned axis=0;axis<3;++axis){
            const float v=frame.basis[(2-axis)*3+a];out.position[a]+=local.position[axis]*v;
            for(unsigned row=0;row<3;++row)out.basis[row*3+a]+=local.basis[row*3+axis]*v;
        }
    }
    return out;
}
// Points use the same native Z/Y/X storage as the pose helpers above.
template<class Transform>Vec3 LocalPosition(const Transform& frame,Vec3 point){
    const auto delta=Add(point,{-frame.position[0],-frame.position[1],-frame.position[2]});
    return {Dot(delta,{frame.basis[6],frame.basis[7],frame.basis[8]}),
            Dot(delta,{frame.basis[3],frame.basis[4],frame.basis[5]}),
            Dot(delta,{frame.basis[0],frame.basis[1],frame.basis[2]})};
}
template<class Transform>Vec3 Direction(const Transform& frame,Vec3 axis){
    return Add(Scale({frame.basis[6],frame.basis[7],frame.basis[8]},axis.x),
        Add(Scale({frame.basis[3],frame.basis[4],frame.basis[5]},axis.y),
            Scale({frame.basis[0],frame.basis[1],frame.basis[2]},axis.z)));
}
template<class Transform>Vec3 WorldPosition(const Transform& frame,Vec3 point){
    return Add({frame.position[0],frame.position[1],frame.position[2]},Direction(frame,point));
}
constexpr Vec3 DefaultMagazinePalm{.075f,0,.015f};
constexpr float MagazinePalmClearance=.005f;
template<class Transform>Vec3 MagazinePalmCenter(const Transform& wrist,float units,Vec3 palm=DefaultMagazinePalm){
    return WorldPosition(wrist,Scale(palm,units));
}
template<class Transform>void RelaxMagazineWrist(Transform& wrist,Vec3 forearm,float units,Vec3 palm=DefaultMagazinePalm){
    forearm=Unit(forearm);
    const Vec3 fingers{wrist.basis[6],wrist.basis[7],wrist.basis[8]},normal{wrist.basis[0],wrist.basis[1],wrist.basis[2]};
    const auto sagittal=std::hypot(Dot(forearm,fingers),Dot(forearm,normal));
    if(sagittal<.2f)return;
    // Positive bends the fingers away from the palm. Rotate around the
    // thumb axis, preserving the actual point on the magazine in the palm.
    constexpr float radians=.01745329252f;
    const float bend=std::atan2(Dot(forearm,normal),Dot(forearm,fingers));
    const float correction=std::clamp(bend-std::clamp(bend,-33*radians,32*radians),-20*radians,20*radians);
    if(std::fabs(correction)<.001f)return;
    const auto pivot=MagazinePalmCenter(wrist,units,palm);
    const float c=std::cos(correction),s=std::sin(correction);
    const auto nextFingers=Add(Scale(fingers,c),Scale(normal,s));
    const auto nextNormal=Add(Scale(normal,c),Scale(fingers,-s));
    wrist.basis[0]=nextNormal.x;wrist.basis[1]=nextNormal.y;wrist.basis[2]=nextNormal.z;
    wrist.basis[6]=nextFingers.x;wrist.basis[7]=nextFingers.y;wrist.basis[8]=nextFingers.z;
    const auto shift=Add(pivot,Scale(MagazinePalmCenter(wrist,units,palm),-1));
    wrist.position[0]+=shift.x;wrist.position[1]+=shift.y;wrist.position[2]+=shift.z;
}
struct MagazineFace {Vec3 outward{},point{};};
inline MagazineFace ContactFace(Vec3 normal,Vec3 length,float halfDepth,float halfWidth,
    Vec3 approach,Vec3 palmOutward,float halfLength,float clearance){
    const auto side=Unit(Cross(normal,length));
    const float normalAlignment=Dot(normal,palmOutward),sideAlignment=Dot(side,palmOutward);
    const bool broad=std::fabs(normalAlignment)>=std::fabs(sideAlignment)||halfWidth<=0;
    const auto outward=broad?Scale(normal,normalAlignment<0?-1.f:1.f):Scale(side,sideAlignment<0?-1.f:1.f);
    const auto across=broad?side:normal;
    const float extent=broad?halfDepth:halfWidth;
    const float span=broad?halfWidth:halfDepth;
    const float along=std::clamp(Dot(approach,length),-halfLength*.55f,0.f);
    return {outward,Add(Scale(outward,extent+clearance),
        Add(Scale(length,along),Scale(across,std::clamp(Dot(across,approach),-span*.35f,span*.35f))))};
}
inline Pose Palm(const float basis[9],const float position[3],unsigned hand){
    const float thumb=hand?1.f:-1.f;
    Pose p{{position[0],position[1],position[2]},{basis[3]*thumb,basis[4]*thumb,basis[5]*thumb},{basis[0],basis[1],basis[2]}};
    p.position=HandPalm::Center<Vec3>(basis,position);return p;
}
inline Pose Magazine(Pose p,const ReloadLogic::Config& c){
    // Physical-hand bridge gives the wrist target. Seat the magazine in the
    // palm, independently of slide/pickup position and of model pivot offsets.
    const Vec3 right=Unit(Cross(p.up,p.forward));
    p.position=Add(p.position,Add(Scale(right,c.magazineGripOffset.x),Add(Scale(p.up,c.magazineGripOffset.y),Scale(p.forward,c.magazineGripOffset.z))));
    const float pitch=c.magazineGripPitchDegrees*.01745329252f;
    const auto f=p.forward,u=p.up;
    p.forward=Add(Scale(f,std::cos(pitch)),Scale(u,std::sin(pitch)));
    p.up=Add(Scale(u,std::cos(pitch)),Scale(f,-std::sin(pitch)));
    const float roll=c.magazineGripRollDegrees*.01745329252f;
    p.up=Add(Scale(p.up,std::cos(roll)),Scale(Unit(Cross(p.up,p.forward)),std::sin(roll)));
    return p;
}
inline void MagazineModelBasis(const Pose& tip,Vec3 length,Vec3 normal,bool rightHand,float basis[9]){
    // Keep the feed end against the thumb. The mirrored palm holds the
    // opposite broad face so the cartridges point the same way.
    if(rightHand)normal=Scale(normal,-1);
    const auto side=Cross(normal,length),worldSide=Cross(tip.up,tip.forward);
    const float n[]{normal.x,normal.y,normal.z},l[]{length.x,length.y,length.z},r[]{side.x,side.y,side.z};
    const float u[]{tip.up.x,tip.up.y,tip.up.z},f[]{tip.forward.x,tip.forward.y,tip.forward.z},w[]{worldSide.x,worldSide.y,worldSide.z};
    for(unsigned axis=0;axis<3;++axis)for(unsigned a=0;a<3;++a)basis[(2-axis)*3+a]=u[a]*n[axis]+f[a]*l[axis]+w[a]*r[axis];
}
inline float MagazineFacing(const float basis[9],Vec3 localFront,Vec3 barrel,Vec3 insertion){
    Vec3 front{};
    const float components[]{localFront.z,localFront.y,localFront.x};
    for(unsigned row=0;row<3;++row)front=Add(front,Scale({basis[row*3],basis[row*3+1],basis[row*3+2]},components[row]));
    const auto axis=Unit(insertion);
    const auto from=Unit(Add(front,Scale(axis,-Dot(front,axis))));
    const auto desired=Unit(Add(barrel,Scale(axis,-Dot(barrel,axis))));
    return Dot(from,desired);
}
// Relative rotation is proper even though native model bases are reflected.
// Slerp via axis/angle keeps all intermediate model frames rigid, including
// opposite roll, rather than flattening the magazine during insertion.
inline void BlendBasis(const float* from,const float* to,float t,float* output){
    if(t<=0||t>=1){const float* source=t<=0?from:to;for(unsigned i=0;i<9;++i)output[i]=source[i];return;}
    float d[9]{};
    for(unsigned a=0;a<3;++a)for(unsigned b=0;b<3;++b)
        for(unsigned row=0;row<3;++row)d[a*3+b]+=to[row*3+a]*from[row*3+b];
    const float angle=std::acos(std::clamp((d[0]+d[4]+d[8]-1)*.5f,-1.f,1.f));
    Vec3 axis{d[7]-d[5],d[2]-d[6],d[3]-d[1]};
    if(angle>3.13f){
        unsigned k=d[4]>d[0]?1:0;if(d[8]>d[k*3+k])k=2;
        float v[3]{};v[k]=std::sqrt(std::max(0.f,(d[k*3+k]+1)*.5f));
        for(unsigned j=0;j<3;++j)if(j!=k)v[j]=(d[k*3+j]+d[j*3+k])/(4*std::max(.001f,v[k]));
        axis={v[0],v[1],v[2]};
    }
    axis=Unit(axis);const float c=std::cos(angle*t),sn=std::sin(angle*t);
    for(unsigned row=0;row<3;++row){
        Vec3 v{from[row*3],from[row*3+1],from[row*3+2]};
        const auto r=angle<.0001f?v:Add(Add(Scale(v,c),Scale(Cross(axis,v),sn)),Scale(axis,Dot(axis,v)*(1-c)));
        output[row*3]=r.x;output[row*3+1]=r.y;output[row*3+2]=r.z;
    }
}
template<class Transform>Transform Blend(const Transform& from,const Transform& to,float t){
    Transform pose=to;
    BlendBasis(from.basis,to.basis,t,pose.basis);
    for(unsigned a=0;a<3;++a)pose.position[a]=from.position[a]*(1-t)+to.position[a]*t;
    return pose;
}
inline float BasisAlignment(const float first[9],const float second[9]){
    float sum=0;
    for(unsigned i=0;i<9;++i)sum+=first[i]*second[i];
    return sum;
}
template<class Transform>Transform AlignMagazineApproach(const Transform& held,const Transform& receiver,
    Vec3 gripPivot,float tipDistance,float feedAlignment){
    if(!held.valid||!receiver.valid||!std::isfinite(tipDistance)||feedAlignment<.55f)return held;
    const float t=std::clamp((.235f-tipDistance)/.145f,0.f,1.f);
    if(t<=0)return held;
    auto pose=held;
    const auto localPivot=LocalPosition(held,gripPivot);
    BlendBasis(held.basis,receiver.basis,t*t*(3-2*t),pose.basis);
    const auto centre=Add(gripPivot,Scale(Direction(pose,localPivot),-1));
    pose.position[0]=centre.x;pose.position[1]=centre.y;pose.position[2]=centre.z;
    return pose;
}
template<class Transform>Transform SeatMagazine(const Transform& target,const Transform& start,Vec3 axis,float progress){
    const auto from=InFrame(target,start);
    const auto ease=[](float t){t=std::clamp(t,0.f,1.f);return t*t*(3-2*t);};
    const auto align=ease(progress/.32f);
    const auto insert=ease((progress-.32f)/.68f);
    const Vec3 offset{start.position[0],start.position[1],start.position[2]};
    // Centre the feed end while it is below the mouth. Once aligned, travel
    // only along the receiver's insertion axis, even if the gun is moving.
    const auto axial=Scale(axis,Dot(offset,axis));
    const auto shift=WorldPosition(target,Add(Scale(offset,1-align),Scale(axial,align-insert)));
    auto pose=Blend(from,target,align);
    pose.position[0]=shift.x;pose.position[1]=shift.y;pose.position[2]=shift.z;
    return pose;
}
inline Pose Guide(Pose tip,const Pose& well,float radius,float angle){
    const Vec3 delta=Add(tip.position,Scale(well.position,-1));
    if(Dot(Unit(tip.forward),Unit(well.forward))<std::cos(angle*.01745329252f))return tip;
    const float distance=std::sqrt(Dot(delta,delta));
    float t=std::clamp((radius*.65f-distance)/(radius*.45f),0.f,1.f);t=t*t*(3-2*t);
    const float along=std::min(0.f,Dot(delta,well.forward));
    const Vec3 target=Add(well.position,Scale(well.forward,along));
    tip.position=Add(Scale(tip.position,1-t),Scale(target,t));
    // Preserve the grasp all the way to contact. The committed Seat animation
    // handles rotation into the socket; approach assistance only translates.
    return tip;
}
}
