#pragma once
#include "../../hands/src/hands_math.hpp"
#include <algorithm>
#include <cmath>

// Pure world-space math. Input poses have already been mapped by HandsMath;
// this module neither reads nor applies the HMD rotation. Distances named
// Meters are physical metres; positions and wrist translations are game units.
namespace InteractionMath {

struct Vec3 { float x=0, y=0, z=0; };
inline Vec3 Read3(const float* value) { return value ? Vec3{value[0],value[1],value[2]} : Vec3{}; }
inline void Write3(Vec3 value,float* output) { if(output){output[0]=value.x;output[1]=value.y;output[2]=value.z;} }

struct TwoHandInput {
    HandsMath::Transform primaryWrist{};
    Vec3 oneHandForward{}, oneHandUp{};
    Vec3 supportPosition{};
    // Primary aim-local right/up/forward, NOT Glacier's matrix row order.
    // CaptureSupportOffset can capture this once when the grip is acquired.
    Vec3 supportOffsetMeters{0,0,0.30f};
    float unitsPerMeter=100;
    float minimumSeparationMeters=0.08f;
    float seconds=0;
    // Exponential angular response in 1/seconds. Zero applies the target
    // immediately. For positive rates alpha = 1-exp(-rate*seconds).
    float smoothingRate=18;
    bool supporting=false;
};
struct TwoHandState {
    // Proper absolute world aim-frame quaternion x/y/z/w, independent of
    // the native wrist's reflection. Reset on primary item/hand changes.
    double rotation[4]{0,0,0,1};
    bool initialized=false;
};
struct TwoHandResult {
    HandsMath::Transform wrist{};
    Vec3 forward{}, up{}, supportAnchor{};
    bool applied=false;
};

namespace Detail {
struct V { double x=0,y=0,z=0; };
struct Q { double x=0,y=0,z=0,w=1; };
inline V Vof(Vec3 a) {return {a.x,a.y,a.z};}
inline bool Finite(V a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z);}
inline V Add(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline V Sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline V Scale(V a,double s){return {a.x*s,a.y*s,a.z*s};}
inline double Dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline V Cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline bool Unit(V a,V& out){const double n=Dot(a,a);if(!Finite(a)||!std::isfinite(n)||n<1e-16)return false;out=Scale(a,1/std::sqrt(n));return true;}
inline bool Float(V a,Vec3& out){Vec3 result{};if(!HandsMath::Detail::ToFloat(a.x,result.x)||!HandsMath::Detail::ToFloat(a.y,result.y)||!HandsMath::Detail::ToFloat(a.z,result.z))return false;out=result;return true;}
inline bool ScaleValid(float value){return std::isfinite(value)&&value>=.001f&&value<=100000;}
inline bool Frame(Vec3 forward,Vec3 up,V& f,V& u,V& r){
    if(!Unit(Vof(forward),f))return false;
    const V original=Vof(up);
    if(!Unit(Sub(original,Scale(f,Dot(original,f))),u)||!Unit(Cross(u,f),r))return false;
    return true;
}
inline bool Unit(Q a,Q& out){
    const double n=a.x*a.x+a.y*a.y+a.z*a.z+a.w*a.w;
    if(!std::isfinite(n)||n<1e-16)return false;
    const double s=1/std::sqrt(n);out={a.x*s,a.y*s,a.z*s,a.w*s};return true;
}
inline Q Multiply(Q a,Q b){return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
    a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
    a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
    a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};}
inline Q Inverse(Q q){return {-q.x,-q.y,-q.z,q.w};}
inline V Rotate(Q q,V v){const V a{q.x,q.y,q.z};return Add(v,Scale(Cross(a,Add(Cross(a,v),Scale(v,q.w))),2));}
inline bool FrameRotation(V r,V u,V f,Q& q){
    // Ordinary proper matrix with right/up/forward as COLUMNS.
    const double m[9]{r.x,u.x,f.x,r.y,u.y,f.y,r.z,u.z,f.z};
    Q value{};const double trace=m[0]+m[4]+m[8];
    if(trace>0){const double s=std::sqrt(trace+1)*2;value={ (m[7]-m[5])/s,(m[2]-m[6])/s,(m[3]-m[1])/s,.25*s };}
    else if(m[0]>m[4]&&m[0]>m[8]){const double s=std::sqrt(1+m[0]-m[4]-m[8])*2;value={.25*s,(m[1]+m[3])/s,(m[2]+m[6])/s,(m[7]-m[5])/s};}
    else if(m[4]>m[8]){const double s=std::sqrt(1+m[4]-m[0]-m[8])*2;value={(m[1]+m[3])/s,.25*s,(m[5]+m[7])/s,(m[2]-m[6])/s};}
    else {const double s=std::sqrt(1+m[8]-m[0]-m[4])*2;value={(m[2]+m[6])/s,(m[5]+m[7])/s,.25*s,(m[3]-m[1])/s};}
    return Unit(value,q);
}
inline bool Align(V from,V to,V stableUp,V stableRight,Q& out){
    V a{},b{};if(!Unit(from,a)||!Unit(to,b))return false;
    const double cosine=std::max(-1.0,std::min(1.0,Dot(a,b)));
    if(cosine>1-1e-12){out={};return true;}
    if(cosine<-1+1e-10){
        // A 180 degree turn has no unique cross axis. Preserve the aim's
        // up/roll rather than picking a discontinuous global-world axis.
        V axis{};
        if(!Unit(Sub(stableUp,Scale(a,Dot(stableUp,a))),axis)&&
           !Unit(Sub(stableRight,Scale(a,Dot(stableRight,a))),axis))return false;
        out={axis.x,axis.y,axis.z,0};return true;
    }
    const V axis=Cross(a,b);return Unit(Q{axis.x,axis.y,axis.z,1+cosine},out);
}
inline Q Slerp(Q from,Q to,double alpha){
    double dot=from.x*to.x+from.y*to.y+from.z*to.z+from.w*to.w;
    if(dot<0){to={-to.x,-to.y,-to.z,-to.w};dot=-dot;}
    dot=std::max(-1.0,std::min(1.0,dot));Q result{};
    if(dot>.999999){result={from.x+(to.x-from.x)*alpha,from.y+(to.y-from.y)*alpha,
        from.z+(to.z-from.z)*alpha,from.w+(to.w-from.w)*alpha};}
    else {const double theta=std::acos(dot),sine=std::sin(theta);
        const double a=std::sin((1-alpha)*theta)/sine,b=std::sin(alpha*theta)/sine;
        result={from.x*a+to.x*b,from.y*a+to.y*b,from.z*a+to.z*b,from.w*a+to.w*b};}
    Q normalized{};Unit(result,normalized);return normalized;
}
inline V Local(V offset,V r,V u,V f){return Add(Add(Scale(r,offset.x),Scale(u,offset.y)),Scale(f,offset.z));}
} // namespace Detail

// Capture a support anchor without moving the barrel at acquisition. The
// attachment remains aim-local as the primary hand and weapon turn afterwards.
// False leaves output unchanged. Inputs may use either left/right primary hand.
inline bool CaptureSupportOffset(Vec3 primaryPosition,Vec3 forward,Vec3 up,
                                 Vec3 supportPosition,float unitsPerMeter,
                                 float minimumSeparationMeters,Vec3& output){
    using namespace Detail;
    V f{},u{},r{};const V primary=Vof(primaryPosition),support=Vof(supportPosition);
    if(!ScaleValid(unitsPerMeter)||!std::isfinite(minimumSeparationMeters)||minimumSeparationMeters<=0||
       !Finite(primary)||!Finite(support)||!Frame(forward,up,f,u,r))return false;
    const V delta=Scale(Sub(support,primary),1/unitsPerMeter);
    if(Dot(delta,delta)<static_cast<double>(minimumSeparationMeters)*minimumSeparationMeters)return false;
    Vec3 result{};if(!Float({Dot(delta,r),Dot(delta,u),Dot(delta,f)},result))return false;
    output=result;return true;
}

struct SupportPose {
    Vec3 offsetMeters{};
    // Wrist rows expressed in the weapon's right/up/forward frame.
    float axes[9]{};
};

inline bool CaptureSupportPose(Vec3 primaryPosition,Vec3 forward,Vec3 up,
                               const HandsMath::Transform& support,float unitsPerMeter,
                               SupportPose& output) {
    using namespace Detail;
    SupportPose result{};V f{},u{},r{};
    if(!HandsMath::Detail::ValidTransform(support,false)||!Frame(forward,up,f,u,r)||
       !CaptureSupportOffset(primaryPosition,forward,up,Read3(support.position),unitsPerMeter,.08f,result.offsetMeters))return false;
    for(int row=0;row<3;++row) {
        const V axis=Vof(Read3(support.rotation+row*3));
        Vec3 local{};if(!Float({Dot(axis,r),Dot(axis,u),Dot(axis,f)},local))return false;
        Write3(local,result.axes+row*3);
    }
    output=result;return true;
}

// Keep the authored foregrip socket and exchange wrist anatomy.
// Both native wrists have fingers +X/palm +Z, but
// their thumb axis has opposite sign. Reflecting only the world position
// leaves a right support hand rotated like the left hand or turns it inside out.
inline bool MirrorSupportPose(const SupportPose& input,SupportPose& output) {
    if(!Detail::Finite(Detail::Vof(input.offsetMeters))||
       !HandsMath::Detail::Orthonormal(input.axes,false))return false;
    // This is a WRIST pose, not the centre of the fore-end. A mirrored palm
    // needs the wrist on the opposite side as well as mirrored anatomy.
    SupportPose result=input;result.offsetMeters.x=-input.offsetMeters.x;
    for(int row=0;row<3;++row) {
        const float anatomy=row==1?-1.f:1.f;
        result.axes[row*3]=-input.axes[row*3]*anatomy;
        result.axes[row*3+1]=input.axes[row*3+1]*anatomy;
        result.axes[row*3+2]=input.axes[row*3+2]*anatomy;
    }
    output=result;return true;
}

inline bool PlaceSupportPose(const SupportPose& pose,Vec3 forward,Vec3 up,Vec3 anchor,
                             HandsMath::Transform& output) {
    using namespace Detail;
    V f{},u{},r{};
    if(!HandsMath::Detail::Orthonormal(pose.axes,false)||!Finite(Vof(anchor))||!Frame(forward,up,f,u,r))return false;
    HandsMath::Transform result{};Write3(anchor,result.position);
    for(int row=0;row<3;++row) {
        Vec3 world{};if(!Float(Local(Vof(Read3(pose.axes+row*3)),r,u,f),world))return false;
        Write3(world,result.rotation+row*3);
    }
    if(!HandsMath::Detail::ValidTransform(result,false))return false;
    output=result;return true;
}

// Radius hysteresis for the physical support grip. Feed the current weapon's
// aim frame (the prior corrected output while held), never just an HMD ray.
inline bool SupportNear(Vec3 primaryPosition,Vec3 forward,Vec3 up,Vec3 supportPosition,
                        Vec3 supportOffsetMeters,float unitsPerMeter,bool wasSupporting,
                        float enterRadiusMeters=.12f,float exitRadiusMeters=.22f){
    using namespace Detail;
    V f{},u{},r{};const V primary=Vof(primaryPosition),support=Vof(supportPosition),offset=Vof(supportOffsetMeters);
    if(!ScaleValid(unitsPerMeter)||!Finite(primary)||!Finite(support)||!Finite(offset)||
       !std::isfinite(enterRadiusMeters)||!std::isfinite(exitRadiusMeters)||
       enterRadiusMeters<=0||exitRadiusMeters<enterRadiusMeters||!Frame(forward,up,f,u,r))return false;
    const V anchor=Add(primary,Scale(Local(offset,r,u,f),unitsPerMeter));
    const V delta=Scale(Sub(support,anchor),1/unitsPerMeter);
    const double radius=wasSupporting?exitRadiusMeters:enterRadiusMeters;
    return Dot(delta,delta)<=radius*radius;
}

// Correct the primary wrist and muzzle direction by the SAME proper world
// rotation. This preserves wrist handedness, grip offsets and primary position.
// Invalid data is transactional: neither result nor smoothing state is changed.
// If supporting=false the exact original wrist/forward/up are returned and
// the filter is reset: ordinary one-hand aiming never inherits residual lag.
// Reuse the last solved aim during a bounded missing-support sample. The
// caller owns lifetime/freshness gates. Position still follows the fresh
// primary controller; no pose is inferred for an untracked supporting hand.
inline bool HoldTwoHandAim(const TwoHandInput& input,const TwoHandState& state,TwoHandResult& output){
    using namespace Detail;
    if(!state.initialized||!HandsMath::Detail::ValidTransform(input.primaryWrist,false)||
       !ScaleValid(input.unitsPerMeter)||!Finite(Vof(input.supportOffsetMeters)))return false;
    V f{},u{},r{};Q oneHand{},aim{};
    const Q stored{state.rotation[0],state.rotation[1],state.rotation[2],state.rotation[3]};
    const double norm=stored.x*stored.x+stored.y*stored.y+stored.z*stored.z+stored.w*stored.w;
    if(!std::isfinite(norm)||std::fabs(norm-1)>.002||!Unit(stored,aim)||
       !Frame(input.oneHandForward,input.oneHandUp,f,u,r)||!FrameRotation(r,u,f,oneHand))return false;
    TwoHandResult result{};result.wrist=input.primaryWrist;
    const Q delta=Multiply(aim,Inverse(oneHand));
    for(int row=0;row<3;++row){
        const float* axis=input.primaryWrist.rotation+row*3;Vec3 value{};
        if(!Float(Rotate(delta,{axis[0],axis[1],axis[2]}),value))return false;
        Write3(value,result.wrist.rotation+row*3);
    }
    const V forward=Rotate(aim,{0,0,1}),up=Rotate(aim,{0,1,0}),right=Rotate(aim,{1,0,0});
    if(!Float(forward,result.forward)||!Float(up,result.up)||
       !Float(Add(Vof(Read3(input.primaryWrist.position)),Scale(Local(Vof(input.supportOffsetMeters),right,up,forward),input.unitsPerMeter)),result.supportAnchor)||
       !HandsMath::Detail::ValidTransform(result.wrist,false))return false;
    result.applied=true;output=result;return true;
}
inline bool TwoHandAim(const TwoHandInput& input,TwoHandState& state,TwoHandResult& output){
    using namespace Detail;
    if(!HandsMath::Detail::ValidTransform(input.primaryWrist,false))return false;
    V f{},u{},r{};
    if(!Frame(input.oneHandForward,input.oneHandUp,f,u,r))return false;
    TwoHandResult result{};result.wrist=input.primaryWrist;
    result.forward=input.oneHandForward;result.up=input.oneHandUp;
    if(!input.supporting){state={};output=result;return true;}
    const V primary=Vof(Read3(input.primaryWrist.position)),support=Vof(input.supportPosition),offset=Vof(input.supportOffsetMeters);
    if(!ScaleValid(input.unitsPerMeter)||!Finite(support)||!Finite(offset)||
       !std::isfinite(input.minimumSeparationMeters)||input.minimumSeparationMeters<=0||
       !std::isfinite(input.seconds)||input.seconds<0||input.seconds>10||
       !std::isfinite(input.smoothingRate)||input.smoothingRate<0||input.smoothingRate>1000)return false;
    const V observed=Scale(Sub(support,primary),1/input.unitsPerMeter);
    const double minimumSquared=static_cast<double>(input.minimumSeparationMeters)*input.minimumSeparationMeters;
    if(Dot(observed,observed)<minimumSquared||Dot(offset,offset)<minimumSquared)return false;
    Q oneHand{},correction{};
    if(!FrameRotation(r,u,f,oneHand)||!Align(Local(offset,r,u,f),observed,u,r,correction))return false;
    Q target{};if(!Unit(Multiply(correction,oneHand),target))return false;
    Q previous=oneHand;
    if(state.initialized){
        const Q stored{state.rotation[0],state.rotation[1],state.rotation[2],state.rotation[3]};
        const double norm=stored.x*stored.x+stored.y*stored.y+stored.z*stored.z+stored.w*stored.w;
        if(!std::isfinite(norm)||std::fabs(norm-1)>.002||!Unit(stored,previous))return false;
    }
    const double alpha=input.smoothingRate==0?1:-std::expm1(-static_cast<double>(input.smoothingRate)*input.seconds);
    const Q aim=Slerp(previous,target,alpha);
    // Use the current primary frame as the reference every frame, not last
    // frame's overridden wrist, so native animation cannot accumulate error.
    const Q delta=Multiply(aim,Inverse(oneHand));
    for(int row=0;row<3;++row){
        const float* original=input.primaryWrist.rotation+row*3;
        Vec3 value{};if(!Float(Rotate(delta,{original[0],original[1],original[2]}),value))return false;
        Write3(value,result.wrist.rotation+row*3);
    }
    const V correctedForward=Rotate(aim,{0,0,1}),correctedUp=Rotate(aim,{0,1,0}),correctedRight=Rotate(aim,{1,0,0});
    if(!Float(correctedForward,result.forward)||!Float(correctedUp,result.up)||
       !Float(Add(primary,Scale(Local(offset,correctedRight,correctedUp,correctedForward),input.unitsPerMeter)),result.supportAnchor)||
       !HandsMath::Detail::ValidTransform(result.wrist,false))return false;
    result.applied=true;
    TwoHandState next{};next.rotation[0]=aim.x;next.rotation[1]=aim.y;next.rotation[2]=aim.z;next.rotation[3]=aim.w;next.initialized=true;
    state=next;output=result;return true;
}

} // namespace InteractionMath
