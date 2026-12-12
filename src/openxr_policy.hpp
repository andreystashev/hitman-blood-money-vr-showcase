#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "openxr/openxr.h"
#include "vr_ipc.hpp"
#include "scene_pair.hpp"
#include "../hands/src/hands_tracking.hpp"

// OpenXR and the existing tracking ABI both use metres, +Y up, -Z forward.
// Keep conversion, frame selection and projection rules independent of a runtime.
namespace OpenXRPolicy {
inline XrPosef Identity() { XrPosef p{};p.orientation.w=1;return p; }
inline XrQuaternionf Conjugate(XrQuaternionf q) { return {-q.x,-q.y,-q.z,q.w}; }
inline XrVector3f Rotate(const XrQuaternionf& q,XrVector3f v) {
    const XrVector3f t{2*(q.y*v.z-q.z*v.y),2*(q.z*v.x-q.x*v.z),2*(q.x*v.y-q.y*v.x)};
    return {v.x+q.w*t.x+q.y*t.z-q.z*t.y,v.y+q.w*t.y+q.z*t.x-q.x*t.z,v.z+q.w*t.z+q.x*t.y-q.y*t.x};
}
inline XrQuaternionf Multiply(XrQuaternionf a,XrQuaternionf b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
        a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
inline XrPosef RebaseOffset(const XrPosef& previousOffset,const XrPosef& newOriginInPrevious) {
    const auto& q=newOriginInPrevious.orientation;
    const float invLength=1.f/std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
    const auto inverse=Conjugate({q.x*invLength,q.y*invLength,q.z*invLength,q.w*invLength});
    const auto& a=previousOffset.position;
    const auto& b=newOriginInPrevious.position;
    return {Multiply(inverse,previousOffset.orientation),Rotate(inverse,{a.x-b.x,a.y-b.y,a.z-b.z})};
}
inline bool ValidPose(const XrPosef& p) {
    const auto& q=p.orientation;const auto& v=p.position;
    const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return std::isfinite(n)&&n>.9f&&n<1.1f&&std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
}
// The relative head samples straddle one runtime origin boundary. Express
// the compensating yaw and translation in the old offset space, retaining
// gravity alignment even if the two sampled head rotations differ slightly.
inline bool RebaseFromHead(const XrPosef& offset,const XrPosef& before,const XrPosef& after,XrPosef& result) {
    if(!ValidPose(offset)||!ValidPose(before)||!ValidPose(after))return false;
    const auto q=Multiply(after.orientation,Conjugate(before.orientation));
    const float length=std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
    const auto z=Rotate({q.x/length,q.y/length,q.z/length,q.w/length},{0,0,1});
    if(std::hypot(z.x,z.z)<.25f)return false;
    const float half=.5f*std::atan2(z.x,z.z);
    const XrQuaternionf yaw{0,std::sin(half),0,std::cos(half)};
    const auto p=Rotate(yaw,before.position);
    const auto shift=Rotate(offset.orientation,{after.position.x-p.x,after.position.y-p.y,after.position.z-p.z});
    result={Multiply(offset.orientation,yaw),
        {offset.position.x+shift.x,offset.position.y+shift.y,offset.position.z+shift.z}};
    return ValidPose(result);
}
inline bool NearbyHead(const XrPosef& a,const XrPosef& b){
    if(!ValidPose(a)||!ValidPose(b))return false;
    const auto& x=a.orientation;const auto& y=b.orientation;
    const float dot=x.x*y.x+x.y*y.y+x.z*y.z+x.w*y.w;
    const float ax=x.x*x.x+x.y*x.y+x.z*x.z+x.w*x.w,by=y.x*y.x+y.y*y.y+y.z*y.z+y.w*y.w;
    const float dx=a.position.x-b.position.x,dy=a.position.y-b.position.y,dz=a.position.z-b.position.z;
    return dx*dx+dy*dy+dz*dz<=.25f*.25f&&dot*dot>=.88f*ax*by;
}
inline bool ConvertPose(const XrSpaceLocation& location,XrTime time,DWORD tick,bool positionRequired,Hands::Pose& out) {
    out={};
    const bool orientation=(location.locationFlags&XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)!=0;
    const bool position=(location.locationFlags&XR_SPACE_LOCATION_POSITION_VALID_BIT)!=0;
    if(!orientation||(positionRequired&&!position)||time<=0)return false;
    XrPosef p=location.pose;if(!position)p.position={};if(!ValidPose(p))return false;
    const auto& q=p.orientation;const float n=std::sqrt(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w);
    const float x=q.x/n,y=q.y/n,z=q.z/n,w=q.w/n;
    auto* r=out.rotation;
    r[0]=1-2*(y*y+z*z);r[1]=2*(x*y-z*w);r[2]=2*(x*z+y*w);
    r[3]=2*(x*y+z*w);r[4]=1-2*(x*x+z*z);r[5]=2*(y*z-x*w);
    r[6]=2*(x*z-y*w);r[7]=2*(y*z+x*w);r[8]=1-2*(x*x+y*y);
    if(position){out.position[0]=p.position.x;out.position[1]=p.position.y;out.position[2]=p.position.z;}
    out.orientationValid=true;out.positionValid=position;out.tick=tick;out.sensorTime=time*1e-9;return true;
}
// Existing game consumers use the controller's pointing -Z / up +Y basis.
// OpenXR grip axes describe the closed fist instead, on every runtime. Keep
// its tracked position and obtain pointing orientation from the aim space.
// Head conversion and the separate native Meta/LibOVR path never use this.
inline bool ConvertControllerPose(const XrSpaceLocation& grip,const XrSpaceLocation* aim,
                                 XrTime time,DWORD tick,Hands::Pose& out) {
    out={};
    if(!aim||!(grip.locationFlags&XR_SPACE_LOCATION_POSITION_VALID_BIT)||
       !(aim->locationFlags&XR_SPACE_LOCATION_ORIENTATION_VALID_BIT))return false;
    XrSpaceLocation combined{XR_TYPE_SPACE_LOCATION};
    combined.locationFlags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    combined.pose.position=grip.pose.position;combined.pose.orientation=aim->pose.orientation;
    return ConvertPose(combined,time,tick,true,out);
}
inline float Unit(float v) { return std::isfinite(v)?std::max(0.f,std::min(1.f,v)):0; }
inline float Axis(float v) { return std::isfinite(v)?std::max(-1.f,std::min(1.f,v)):0; }
inline std::uint32_t ButtonMask(unsigned hand,bool primary,bool secondary,bool stick,bool menu) {
    return (primary?(hand?0x1u:0x100u):0)|(secondary?(hand?0x2u:0x200u):0)|
        (stick?(hand?0x4u:0x400u):0)|(!hand&&menu?0x100000u:0);
}
inline XrPosef RenderPose(const VRIPC::EyeMetadata& frame,const float* offset) {
    XrPosef p{{frame.headOrientation[0],frame.headOrientation[1],frame.headOrientation[2],frame.headOrientation[3]},
        {frame.headPosition[0],frame.headPosition[1],frame.headPosition[2]}};
    const auto d=Rotate(p.orientation,{offset[0],offset[1],offset[2]});
    p.position.x+=d.x;p.position.y+=d.y;p.position.z+=d.z;return p;
}
inline XrFovf SourceFov(const float* t) { return {-std::atan(t[0]),std::atan(t[1]),std::atan(t[2]),-std::atan(t[3])}; }
inline bool ValidMetadata(const VRIPC::EyeMetadata& m) {
    if(m.width<16||m.height<16||m.width>VRIPC::kMaxWidth||m.height>VRIPC::kMaxHeight||m.stride!=m.width*4||!m.frameId)return false;
    if(m.poseValid==VRIPC::kUiFrame||m.poseValid==VRIPC::kContextFrame)return true;
    if(m.poseValid!=VRIPC::kSceneFrame&&m.poseValid!=VRIPC::kScopeFrame)return false;
    for(float t:m.fov)if(!std::isfinite(t)||t<=.01f||t>10)return false;
    const float zero[3]{};return std::isfinite(m.sensorTime)&&m.sensorTime>=0&&ValidPose(RenderPose(m,zero));
}
struct Eye { bool available=false;VRIPC::EyeMetadata metadata{}; };
struct Decision { bool scene=false,scope=false,context=false,display=false,pendingScenePair=false;unsigned mono=0; };
inline Decision Choose(const Eye (&eye)[2],DWORD now,std::uint64_t& lastSpecial,bool completedScenePairs=false,bool stableSceneRead=true) {
    Decision d;bool ui[2]{},scope[2]{},context[2]{};
    for(unsigned i=0;i<2;++i){
        context[i]=eye[i].available&&eye[i].metadata.poseValid==VRIPC::kContextFrame;
        ui[i]=eye[i].available&&(eye[i].metadata.poseValid==VRIPC::kUiFrame||context[i]);
        scope[i]=eye[i].available&&eye[i].metadata.poseValid==VRIPC::kScopeFrame;
        if(ui[i]||scope[i])lastSpecial=std::max(lastSpecial,eye[i].metadata.frameId);
    }
    const auto& a=eye[0].metadata;const auto& b=eye[1].metadata;
    const DWORD gap=std::min(a.tick-b.tick,b.tick-a.tick);
    d.scene=eye[0].available&&eye[1].available&&a.width==b.width&&a.height==b.height&&
        !ui[0]&&!ui[1]&&!scope[0]&&!scope[1]&&now-a.tick<=250&&now-b.tick<=250&&gap<=100&&
        a.frameId>lastSpecial&&b.frameId>lastSpecial;
    // Keep the committed pair while the next capture is incomplete. Older
    // camera modules have ordered ids but no exact pair stamp.
    d.pendingScenePair=d.scene&&ScenePair::Required(completedScenePairs,a.frameId,b.frameId)&&!ScenePair::Complete(a.frameId,b.frameId,stableSceneRead);
    if(d.pendingScenePair)d.scene=false;
    const bool special[2]={ui[0]||scope[0],ui[1]||scope[1]};
    d.mono=eye[0].available?0:1;
    if(special[0]||special[1]){d.mono=special[0]?0:1;if(special[0]&&special[1]&&b.frameId>a.frameId)d.mono=1;}
    else if(eye[1].available&&b.frameId>a.frameId)d.mono=1;
    d.scope=scope[d.mono]&&now-eye[d.mono].metadata.tick<=1000&&eye[d.mono].metadata.frameId==lastSpecial;
    d.context=context[d.mono]&&now-eye[d.mono].metadata.tick<=250&&eye[d.mono].metadata.frameId==lastSpecial;
    d.display=d.scene||d.scope||special[0]||special[1];return d;
}
inline XrFovf ScopeFov(const float (&t)[2][4]) {
    const float h=std::max({t[0][0],t[0][1],t[1][0],t[1][1]});
    const float v=std::max({t[0][2],t[0][3],t[1][2],t[1][3]});
    return {-std::atan(h),std::atan(h),std::atan(v),-std::atan(v)};
}
inline XrRect2Di ScopeRect(unsigned width,unsigned height,XrFovf fov) {
    XrRect2Di r{{0,0},{static_cast<int>(width),static_cast<int>(height)}};
    const double aspect=std::tan(fov.angleRight)/std::tan(fov.angleUp);
    if(width&&height&&std::isfinite(aspect)&&aspect>0){
        if(static_cast<double>(width)/height>aspect)r.extent.width=std::max(1,std::min(static_cast<int>(width),static_cast<int>(std::round(height*aspect))));
        else r.extent.height=std::max(1,std::min(static_cast<int>(height),static_cast<int>(std::round(width/aspect))));
        r.offset.x=(static_cast<int>(width)-r.extent.width)/2;r.offset.y=(static_cast<int>(height)-r.extent.height)/2;
    }return r;
}
// IPC v4 renders parallel cameras. Expand canted-eye FOV into the head basis,
// then submit that same parallel pose and FOV rather than claiming it was canted.
inline bool ParallelEye(const XrPosef& head,const XrView& view,float* offset,float* tangent) {
    if(!ValidPose(head)||!ValidPose(view.pose))return false;
    const auto inverse=Conjugate(head.orientation);
    const auto position=Rotate(inverse,{view.pose.position.x-head.position.x,view.pose.position.y-head.position.y,view.pose.position.z-head.position.z});
    offset[0]=position.x;offset[1]=position.y;offset[2]=position.z;
    const auto rotation=Multiply(inverse,view.pose.orientation);
    float minX=10,maxX=-10,minY=10,maxY=-10;
    for(float x:{std::tan(view.fov.angleLeft),std::tan(view.fov.angleRight)})
        for(float y:{std::tan(view.fov.angleDown),std::tan(view.fov.angleUp)}){
            const auto ray=Rotate(rotation,{x,y,-1});if(!std::isfinite(ray.z)||ray.z>=-.001f)return false;
            minX=std::min(minX,ray.x/-ray.z);maxX=std::max(maxX,ray.x/-ray.z);
            minY=std::min(minY,ray.y/-ray.z);maxY=std::max(maxY,ray.y/-ray.z);
        }
    tangent[0]=-minX;tangent[1]=maxX;tangent[2]=maxY;tangent[3]=-minY;
    for(unsigned i=0;i<4;++i)if(!std::isfinite(tangent[i])||tangent[i]<=.01f||tangent[i]>10)return false;
    return true;
}
} // namespace OpenXRPolicy
