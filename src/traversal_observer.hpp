#pragma once
#include "finisher_view.hpp"
#include "camera_anchor.hpp"
#include "native_traversal_movement.hpp"
#include "elevator_transport.hpp"
#include "observer_collision.hpp"
#include "stereo_pose.hpp"
#include "head_locomotion.hpp"
#include <cstdint>
#include <cstring>
#include <cmath>
#include <algorithm>

// These helpers are used only after native movement ownership identifies a
// pipe, ladder, ledge or wall-hug. Ordinary actions keep their existing view.
namespace TraversalObserver {
// A yaw-only exit can reach rendering before the next native hand/room pose.
// Keep the previous complete frame for that short handoff, never relabel an
// old pose as a new reference. Full recenter/other scenes do not own this wait.
struct ReferenceHandoff {
    std::uintptr_t player=0,scene=0;
    std::uint32_t reference=0,tick=0;
    bool Hold(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,std::uint32_t now,bool anchorReady)const{
        return !anchorReady&&player&&scene&&reference&&player==who&&scene==level&&reference==zero&&now-tick<=200;
    }
};
inline bool Rotation(const float matrix[3][3]){
    for(unsigned row=0;row<3;++row)for(unsigned other=0;other<3;++other){
        float dot=0;
        for(unsigned a=0;a<3;++a){
            if(!std::isfinite(matrix[row][a])||!std::isfinite(matrix[other][a]))return false;
            dot+=matrix[row][a]*matrix[other][a];
        }
        if(std::fabs(dot-(row==other?1.f:0.f))>.02f)return false;
    }
    return true;
}
struct EntryLook {
    std::uintptr_t player=0,scene=0;std::uint32_t reference=0;
    HeadPose entry{};bool ready=false;
    void Reset(){*this={};}
    bool Apply(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,bool active,
               const HeadPose& head,float amount,float rotation[3][3]){
        if(!active||!who||!level||!zero){Reset();return false;}
        if(player!=who||scene!=level||reference!=zero){Reset();player=who;scene=level;reference=zero;}
        if(!head.valid||!head.tick||!Rotation(head.r)||!Rotation(rotation)||
           !std::isfinite(amount)||amount<0||amount>1)return false;
        if(!ready){entry=head;ready=true;}
        float relative[3][3];RelativeRotation(entry,head,relative);
        FinisherView::TrackingRotation(rotation,relative,amount,rotation);
        return Rotation(rotation);
    }
};
// Glacier's composed root reverses X/Z. This sets the camera's authored
// heading. Horizontal controls can use the exact guide independently.
inline bool MovementFrame(const float actor[9],float basis[9]){
    float human[9];std::memcpy(human,actor,sizeof(human));
    for(unsigned a=0;a<3;++a){human[a]*=-1;human[6+a]*=-1;}
    const float origin[3]{};float position[3]{};
    return BuildCameraAnchor(human,origin,basis,position);
}
inline bool GuideMovementYaw(const float (&axis)[3],const float (&native)[2],const float (&observer)[2],float& yaw){
    const float length=std::hypot(axis[0],axis[2]);
    const float nativeLength=std::hypot(native[0],native[1]),observerLength=std::hypot(observer[0],observer[1]);
    if(!std::isfinite(length)||!std::isfinite(nativeLength)||!std::isfinite(observerLength)||
        length<.2f||nativeLength<.2f||observerLength<.2f)return false;
    // The engine projects WASD through its own camera before selecting the
    // movement bits. Compare both views along the guide without assigning a
    // fixed direction to D or to the endpoints of a guide.
    const float nativeRight=(axis[0]*native[1]-axis[2]*native[0])/(length*nativeLength);
    const float observerRight=(axis[0]*observer[1]-axis[2]*observer[0])/(length*observerLength);
    if(std::fabs(nativeRight)<.2f||std::fabs(observerRight)<.2f)yaw=1.57079633f;
    else yaw=nativeRight*observerRight<0.f?3.14159265f:0.f;
    return true;
}
// An eye view along a ledge stays in the actor's movement frame. Head look is
// relative to entry and bounded, as with observation through a keyhole. No HMD
// positional orbit or native observer preset can carry this eye through a wall.
struct FirstPersonEye {
    std::uintptr_t player=0,scene=0;std::uint32_t reference=0;
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    HeadPose entry{};bool ready=false,turning=false;
    float yaw=0;
    std::uint32_t tick=0;
    void Reset(){*this={};}
    bool Apply(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,NativeTraversalMovement::Kind kind,
               const HeadPose& head,const float actor[9],float view[12],float rotation[3][3],
               std::uint32_t now=0,const float* animatedForward=nullptr){
        if(!who||!level||!zero||!head.valid||!head.tick||!Rotation(head.r))return false;
        for(unsigned a=0;a<3;++a)if(!std::isfinite(view[9+a]))return false;
        float basis[9]{};
        if(!MovementFrame(actor,basis))return false;
        float target=std::atan2(basis[0],basis[2]);
        if(animatedForward&&std::hypot(animatedForward[0],animatedForward[2])>.45f)
            target=std::atan2(animatedForward[0],animatedForward[2]);
        if(!ready||who!=player||level!=scene||zero!=reference||
           (kind==NativeTraversalMovement::Kind::Hatch&&movement!=kind)){
            player=who;scene=level;reference=zero;entry=head;ready=true;
            yaw=target;turning=false;
        }else if(kind!=NativeTraversalMovement::Kind::Hatch){
            const float delta=std::remainder(target-yaw,6.28318531f);
            // Ledge locomotion contains small turns in its animation loop.
            // Follow a real heading change and keep the eye steady in place.
            if(kind!=NativeTraversalMovement::Kind::Ledge||kind!=movement||turning||std::fabs(delta)>.20f){
                const float limit=now&&tick?std::min(now-tick,50u)*.008f:3.14159265f;
                yaw=std::remainder(yaw+std::clamp(delta,-limit,limit),6.28318531f);
                turning=std::fabs(delta)>std::max(limit,.025f);
            }
        }
        movement=kind;tick=now;
        const float fx=std::sin(yaw),fz=std::cos(yaw);
        const float heading[9]{fx,0,fz,0,1,0,fz,0,-fx};
        float relative[3][3]{};RelativeRotation(entry,head,relative);
        const bool lateral=NativeTraversalMovement::Lateral(kind);
        const float yawLimit=lateral?1.29f:1.40f;
        const float upLimit=lateral?1.05f:1.10f,downLimit=lateral?1.22f:1.10f;
        const float lookYaw=std::clamp(std::atan2(relative[0][2],relative[2][2]),-yawLimit,yawLimit);
        const float pitch=std::clamp(std::atan2(-relative[1][2],std::hypot(relative[0][2],relative[2][2])),-upLimit,downLimit);
        const float cy=std::cos(lookYaw),sy=std::sin(lookYaw),cp=std::cos(pitch),sp=std::sin(pitch);
        const float look[3][3]{{cy,sy*sp,sy*cp},{0,cp,-sp},{-sy,cy*sp,cy*cp}};
        std::memcpy(view,heading,sizeof(heading));std::memcpy(rotation,look,sizeof(look));return true;
    }
};
inline bool ClearPipeEye(const NativeTraversalMovement::PipeGuide& guide,unsigned phase,
                         float units,float eye[3]){
    if(!guide.object||(phase!=1&&(phase<5||phase>8))||!std::isfinite(units)||units<=0)return false;
    for(unsigned a=0;a<3;++a)
        if(!std::isfinite(eye[a])||!std::isfinite(guide.bottom[a])||!std::isfinite(guide.top[a])||
           !std::isfinite(guide.normal[a]))return false;
    const float height=guide.top[1]-guide.bottom[1],normalLength=std::hypot(guide.normal[0],guide.normal[2]);
    if(height<.5f*units||normalLength<.5f)return false;
    const float fraction=std::clamp((eye[1]-guide.bottom[1])/height,0.f,1.f);
    const float dx=eye[0]-(guide.bottom[0]+(guide.top[0]-guide.bottom[0])*fraction);
    const float dz=eye[2]-(guide.bottom[2]+(guide.top[2]-guide.bottom[2])*fraction);
    const float nx=guide.normal[0]/normalLength,nz=guide.normal[2]/normalLength;
    const float outward=dx*nx+dz*nz;
    // Lengthwise release keeps the roof exit continuous as the eye clears
    // the end. Shift along the guide normal, independent of headset yaw.
    const float above=std::max({0.f,guide.bottom[1]-eye[1],eye[1]-guide.top[1]});
    const float blend=std::clamp(1.f-above/(.20f*units),0.f,1.f);
    const float push=std::clamp(.28f*units-outward,0.f,.34f*units)*blend;
    if(push<=0||std::fabs(dx*nz-dz*nx)>.35f*units)return false;
    eye[0]+=nx*push;eye[2]+=nz*push;return true;
}

inline bool AnimatedEye(const float root[3],const float offset[3],float units,float view[12]){
    if(!std::isfinite(units)||units<=0)return false;
    if(std::hypot(offset[0],offset[2])>units*1.35f||offset[1]<-units*1.5f||offset[1]>units*2.4f)return false;
    float position[3]{};
    for(unsigned a=0;a<3;++a){
        position[a]=root[a]+offset[a]+units*(.035f*view[a]+(a==1?.035f:0.f));
        if(!std::isfinite(position[a]))return false;
    }
    std::memcpy(view+9,position,sizeof(position));
    return true;
}

inline bool ActionEye(const float root[3],const float* authoredOffset,float units,float view[12]){
    if(authoredOffset&&AnimatedEye(root,authoredOffset,units,view))return true;
    // Native actor attachments can change parent at the hatch. Until the
    // sampled rig belongs to the new root, use that root's standing eye.
    const float fallback[]{0,TrackingReference::EyeReferenceMeters*units,0};
    return AnimatedEye(root,fallback,units,view);
}

inline void BlendBasis(float basis[9],const float from[9],float remaining){
    float current[3][3]{},previous[3][3]{},blended[3][3]{};
    for(unsigned row=0;row<3;++row){
        std::memcpy(current[row],basis+(2-row)*3,sizeof(current[row]));
        std::memcpy(previous[row],from+(2-row)*3,sizeof(previous[row]));
    }
    if(!Rotation(current)||!Rotation(previous))return;
    FinisherView::TrackingRotation(current,previous,remaining,blended);
    for(unsigned row=0;row<3;++row)std::memcpy(basis+(2-row)*3,blended[row],sizeof(blended[row]));
}

struct LiftViewSample {
    std::uintptr_t player=0,scene=0;
    std::uint32_t tick=0;
    ElevatorTransport::Carrier carrier{};
    float view[12]{};
    bool Recent(std::uintptr_t who,std::uintptr_t level,std::uint32_t now,std::uint32_t limit)const{
        return who&&level&&player==who&&scene==level&&tick&&now-tick<=limit;
    }
    bool Follow(const ElevatorTransport::Carrier& next,float units,float out[12])const{
        if(!carrier.object||carrier.object!=next.object||carrier.ref!=next.ref||!ElevatorTransport::Finite(next.position))return false;
        float delta[3]{},distance=0;
        for(unsigned a=0;a<3;++a){delta[a]=next.position[a]-carrier.position[a];distance+=delta[a]*delta[a];}
        if(!std::isfinite(distance)||distance>2.25f*units*units)return false;
        std::memcpy(out,view,sizeof(view));
        for(unsigned a=0;a<3;++a)out[9+a]+=delta[a];
        return true;
    }
    void Remember(std::uintptr_t who,std::uintptr_t level,const ElevatorTransport::Carrier& support,std::uint32_t now,const float center[12]){
        player=who;scene=level;tick=now;carrier=support;std::memcpy(view,center,sizeof(view));
    }
};

struct LiftStereoView {
    StereoPose::Latch<LiftViewSample> pair;
    bool Apply(StereoPose::Frame eye,std::uintptr_t player,std::uintptr_t scene,std::uint32_t reference,
               std::uint32_t now,const ElevatorTransport::Carrier& support,float units,float center[12]){
        if(!support.object||!player||!scene||!eye.enabled)return false;
        const auto identity=(std::uint64_t(player)<<32)|reference;
        LiftViewSample view;
        if(eye.eye==1)return pair.Read(eye,scene,identity,now,view)&&view.Follow(support,units,center);
        view.Remember(player,scene,support,now,center);
        pair.Resolve(eye,scene,identity,now,view);
        return false;
    }
};

struct AnimatedEyeFollow {
    std::uintptr_t support=0;
    std::uint32_t tick=0,lastAuthored=0;
    float offset[3]{};
    void Reset(){*this={};}
    bool Apply(std::uintptr_t carrier,const float supportPoint[3],const float root[3],const float* authored,
               float units,std::uint32_t now,float view[12],const float* previous=nullptr){
        if(!carrier||!ElevatorTransport::Finite(supportPoint)||!std::isfinite(units)||units<=0)return false;
        if(carrier!=support){Reset();support=carrier;}
        const float fallback[]{0,TrackingReference::EyeReferenceMeters*units,0};
        float sample[12]{};std::memcpy(sample,view,9*sizeof(float));
        const bool valid=authored&&AnimatedEye(root,authored,units,sample);
        if(valid)lastAuthored=now;
        else if(!AnimatedEye(root,fallback,units,sample))return false;
        if(!tick){
            float distance=0;
            if(previous)for(unsigned a=0;a<3;++a){const float d=previous[a]-sample[9+a];distance+=d*d;}
            const float* seed=previous&&std::isfinite(distance)&&distance<.36f*units*units?previous:sample+9;
            for(unsigned a=0;a<3;++a)offset[a]=seed[a]-supportPoint[a];
        }else if(valid||!lastAuthored||now-lastAuthored>150){
            const float blend=1.f-std::exp(-float(std::min(now-tick,50u))/85.f);
            for(unsigned a=0;a<3;++a)offset[a]+=(sample[9+a]-supportPoint[a]-offset[a])*blend;
        }
        // Smooth the eye relative to its support. Root movement and headset
        // rotation still apply immediately.
        tick=now;
        for(unsigned a=0;a<3;++a)view[9+a]=supportPoint[a]+offset[a];
        return ElevatorTransport::Finite(view+9);
    }
};

struct HatchExit {
    std::uintptr_t player=0,scene=0;
    std::uint32_t sample=0,started=0,duration=240;
    float localEye[3]{},heading[9]{};
    bool blendHeading=false;
    void Remember(std::uintptr_t who,std::uintptr_t level,std::uint32_t now,
                  const float root[3],const float center[3],const float* basis=nullptr,std::uint32_t blendMs=240){
        player=who;scene=level;sample=now;started=0;duration=blendMs;
        for(unsigned a=0;a<3;++a)localEye[a]=center[a]-root[a];
        blendHeading=basis!=nullptr;
        if(basis)std::memcpy(heading,basis,sizeof(heading));
    }
    bool Available(std::uintptr_t who,std::uintptr_t level,std::uint32_t now)const{
        // This is a measured displacement from the actor, so a yaw-only
        // tracking realignment on the first ordinary frame can keep it.
        return who&&level&&who==player&&level==scene&&sample&&
            (started?now-started<duration:now-sample<=180);
    }
    bool Apply(const float root[3],float units,std::uint32_t now,float position[3],float* basis=nullptr){
        // The first ordinary draw can still use the bridged action eye while
        // hands publishes the standing anchor. Blend to the current anchor
        // each draw so that its later arrival cannot bypass the transition.
        float difference[3]{},distance=0;
        for(unsigned a=0;a<3;++a){
            difference[a]=root[a]+localEye[a]-position[a];distance+=difference[a]*difference[a];
        }
        if(!std::isfinite(distance)||distance>1.69f*units*units){sample=0;return false;}
        if(!started)started=now;
        const float t=float(now-started)/float(duration);
        const float remaining=(1.f-t)*(1.f-t)*(1.f+2.f*t);
        for(unsigned a=0;a<3;++a)position[a]+=difference[a]*remaining;
        if(blendHeading&&basis)BlendBasis(basis,heading,remaining);
        return true;
    }
};

struct RoofEye {
    std::uintptr_t player=0,level=0,action=0,carrier=0,hatch=0;
    std::uint32_t reference=0,tick=0,entered=0;
    HeadPose entry{};
    float offset[3]{},heading=0,entryBasis[9]{},entryOffset[3]{};
    void Reset(){*this={};}
    bool RecentlyApplied(std::uintptr_t who,std::uintptr_t scene,std::uint32_t now)const{
        return who==player&&scene==level&&tick&&now-tick<=350;
    }
    bool Matches(std::uintptr_t who,std::uintptr_t scene,std::uint32_t zero,std::uintptr_t owner,
                 std::uintptr_t support,std::uintptr_t opening)const{
        return player==who&&level==scene&&action==owner&&reference==zero&&carrier==support&&hatch==opening;
    }
    bool Apply(std::uintptr_t who,std::uintptr_t scene,std::uint32_t zero,std::uintptr_t ownedAction,
               std::uintptr_t support,const float supportPoint[3],std::uintptr_t opening,const float hatchPoint[3],
               const float actor[9],const float root[3],
               const HeadPose& pose,float units,std::uint32_t now,float view[12],const float* previousView=nullptr){
        if(!who||!scene||!zero||!ownedAction||!support||!opening||!pose.valid||!pose.tick||!Rotation(pose.r)||
           !std::isfinite(units)||units<=0)return false;
        if(!Matches(who,scene,zero,ownedAction,support,opening)){
            float rootDistance=0,hatchDistance=0;
            for(unsigned a=0;a<3;++a){
                if(!std::isfinite(root[a])||!std::isfinite(hatchPoint[a])||!std::isfinite(supportPoint[a]))return false;
                const float delta=root[a]-hatchPoint[a];
                rootDistance+=delta*delta;
                offset[a]=hatchPoint[a]-supportPoint[a];
                hatchDistance+=offset[a]*offset[a];
            }
            if(rootDistance>9.f*units*units||hatchDistance>36.f*units*units)return false;
            float x=root[0]-hatchPoint[0],z=root[2]-hatchPoint[2];
            if(std::hypot(x,z)<.10f*units){
                float basis[9]{};
                if(!MovementFrame(actor,basis))return false;
                x=-basis[0];z=-basis[2];
            }
            // Lean over the rim on Hitman's side of this opening. At the roof
            // plane the sightline crosses the gap near its centre.
            heading=std::atan2(-x,-z);
            offset[0]-=.36f*units*std::sin(heading);
            offset[1]+=.62f*units;
            offset[2]-=.36f*units*std::cos(heading);
            entered=0;
            if(previousView){
                float distance=0;
                for(unsigned a=0;a<3;++a){
                    entryOffset[a]=previousView[9+a]-supportPoint[a];
                    const float d=entryOffset[a]-offset[a];distance+=d*d;
                }
                if(std::isfinite(distance)&&distance<=2.25f*units*units){
                    std::memcpy(entryBasis,previousView,sizeof(entryBasis));entered=now;
                }
            }
            player=who;level=scene;hatch=opening;
            action=ownedAction;reference=zero;carrier=support;entry=pose;
        }
        for(unsigned a=0;a<3;++a){view[9+a]=supportPoint[a]+offset[a];if(!std::isfinite(view[9+a]))return false;}
        float delta[3][3]{};RelativeRotation(entry,pose,delta);
        const float yaw=heading-std::clamp(std::atan2(delta[0][2],delta[2][2]),-.79f,.79f);
        const float pitch=std::atan2(-delta[1][2],std::hypot(delta[0][2],delta[2][2]));
        const float downAngle=std::clamp(std::atan2(1.22f,.36f)-pitch,.60f,1.47f);
        const float x=std::sin(yaw),z=std::cos(yaw),c=std::cos(downAngle),s=std::sin(downAngle);
        const float basis[9]{x*c,-s,z*c,x*s,c,z*s,z,0,-x};
        std::memcpy(view,basis,sizeof(basis));
        if(entered&&now-entered<200){
            const float t=float(now-entered)/200.f;
            const float remaining=(1.f-t)*(1.f-t)*(1.f+2.f*t);
            BlendBasis(view,entryBasis,remaining);
            for(unsigned a=0;a<3;++a)view[9+a]+=(entryOffset[a]-offset[a])*remaining;
        }
        tick=now;
        return true;
    }
};

template<class Probe> ObserverCollision::Hit EyePath(const float anchor[3],float units,const float view[12],Probe probe){
    if(!std::isfinite(units)||units<=0)return {};
    float offset[3]{};
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(anchor[a])||!std::isfinite(view[9+a]))return {};
        offset[a]=view[9+a]-anchor[a];
    }
    const float distance=std::hypot(offset[0],offset[1],offset[2]);
    if(distance<.01f*units)return {true,false,1};
    float fraction=1;
    constexpr float margins[5][2]{{0,0},{-.06f,0},{.06f,0},{0,-.045f},{0,.045f}};
    for(const auto& margin:margins){
        float start[3],end[3];
        for(unsigned a=0;a<3;++a){
            start[a]=anchor[a]+units*(margin[0]*view[6+a]+margin[1]*view[3+a]);
            end[a]=start[a]+offset[a];
        }
        const auto hit=probe(start,end);
        if(!hit.valid||!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1)return {};
        if(hit.hit)fraction=std::min(fraction,std::max(0.f,hit.fraction-.07f*units/distance));
        if(fraction<=0)break;
    }
    return {true,fraction<1,fraction};
}
// Balcony jumps already have a usable native eye which backs up their sweep.
template<class Probe> bool ClearBalconyEye(const float authored[3],float units,float view[12],Probe probe){
    if(!std::isfinite(units)||units<=0||!ElevatorTransport::Finite(authored)||!ElevatorTransport::Finite(view+9))return false;
    const auto clearance=EyePath(authored,units,view,probe);
    const float fraction=clearance.valid?clearance.fraction:0;
    if(fraction==1)return false;
    for(unsigned a=0;a<3;++a)view[9+a]=authored[a]+(view[9+a]-authored[a])*fraction;
    return true;
}

struct CheckedActionEye {
    std::uintptr_t player=0,scene=0;
    std::uint32_t reference=0,lastSafe=0;
    NativeTraversalMovement::Kind kind=NativeTraversalMovement::Kind::None;
    float safe[3]{},anchor[3]{};
    AnimatedEyeFollow follow;
    void Begin(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,NativeTraversalMovement::Kind movement){
        if(player==who&&scene==level&&reference==zero&&kind==movement)return;
        *this={};player=who;scene=level;reference=zero;kind=movement;
    }
    template<class Probe> bool Clip(const float base[3],float units,std::uint32_t now,float view[12],Probe probe){
        const auto result=EyePath(base,units,view,probe);
        if(!result.valid){
            // Keep the previous checked eye through a brief collision-read
            // failure, only while its world anchor is still nearby.
            const float drift=std::hypot(base[0]-anchor[0],base[1]-anchor[1],base[2]-anchor[2]);
            const bool retained=lastSafe&&now-lastSafe<=120&&drift<=.14f*units;
            std::memcpy(view+9,retained?safe:base,sizeof(safe));
            return true;
        }
        for(unsigned a=0;a<3;++a)safe[a]=view[9+a]=base[a]+(view[9+a]-base[a])*result.fraction;
        std::memcpy(anchor,base,sizeof(anchor));lastSafe=now;
        return result.hit;
    }
};

// A climbing actor can put the clearance-ray origin inside the wall. In that
// case the game's current observer camera is still a valid rendered view.
// Use its whole frame, without an unverified preset eye or a stale clearance.
inline bool NativeView(const float nativeBasis[9],const float nativeEye[3],
                       const float look[3][3],float view[12],float controls[9]){
    float orientation[3][3];std::memcpy(orientation,nativeBasis,sizeof(orientation));
    if(!Rotation(orientation)||!Rotation(look))return false;
    for(unsigned a=0;a<3;++a)if(!std::isfinite(nativeEye[a]))return false;
    float next[12];std::memcpy(next,nativeBasis,9*sizeof(float));
    std::memcpy(next+9,nativeEye,3*sizeof(float));ApplyHeadRotation(next,look);
    std::memcpy(view,next,sizeof(next));std::memcpy(controls,nativeBasis,9*sizeof(float));return true;
}

// Collision may select the opposite shoulder or native eye. Rotate the base
// observer frame by the change of look-at ray, carrying its already-applied
// HMD look and roll with it instead of forcing the user's gaze at the actor.
// Using the pre-collision eye also preserves the parallax from a physical lean.
inline bool Retarget(const float target[3],const float fromEye[3],const float toEye[3],float basis[9]){
    float frames[2][3][3]{};
    for(unsigned n=0;n<2;++n){
        const auto eye=n?toEye:fromEye;auto& f=frames[n][0];auto& u=frames[n][1];auto& r=frames[n][2];
        float length=0;
        for(unsigned a=0;a<3;++a){
            if(!std::isfinite(target[a])||!std::isfinite(eye[a]))return false;
            f[a]=target[a]-eye[a];length+=f[a]*f[a];
        }
        length=std::sqrt(length);if(!std::isfinite(length)||length<.001f)return false;
        for(float& value:f)value/=length;
        const float horizontal=std::hypot(f[0],f[2]);if(horizontal<.001f)return false;
        r[0]=f[2]/horizontal;r[2]=-f[0]/horizontal;
        u[0]=f[1]*r[2];u[1]=f[2]*r[0]-f[0]*r[2];u[2]=-f[1]*r[0];
    }
    float next[9]{};
    for(unsigned row=0;row<3;++row){
        float relative[3]{};
        for(unsigned a=0;a<3;++a){
            if(!std::isfinite(basis[3*row+a]))return false;
            for(unsigned k=0;k<3;++k)relative[k]+=basis[3*row+a]*frames[0][k][a];
        }
        for(unsigned a=0;a<3;++a)for(unsigned k=0;k<3;++k)next[3*row+a]+=relative[k]*frames[1][k][a];
    }
    for(float value:next)if(!std::isfinite(value))return false;
    std::memcpy(basis,next,sizeof(next));return true;
}

// A clearance belongs to an actual world ray, not a distance fraction that
// can be carried across presets, actor motion or HMD translation. Every
// candidate, including the previous safe eye, is queried from today's target.
struct SafeEye {
    using Query=bool(*)(const float*,float*,float,void*);
    std::uintptr_t player=0,scene=0;std::uint32_t reference=0;
    float previous[3]{};bool ready=false;
    void Reset(){*this={};}
    bool Apply(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,
               const float target[3],float eye[3],float units,Query query,void* user,
               const float* nativeEye=nullptr,const float* mirroredEye=nullptr){
        if(!who||!level||!zero||!query||!std::isfinite(units)||units<=0)return false;
        if(player!=who||scene!=level||reference!=zero){Reset();player=who;scene=level;reference=zero;}
        for(unsigned a=0;a<3;++a)if(!std::isfinite(target[a]))return false;
        float best[3]{},clearance=0;bool found=false;
        const auto accept=[&](const float* candidate){
            if(!candidate)return false;
            float limited[3],distance=0;
            for(unsigned a=0;a<3;++a){
                if(!std::isfinite(candidate[a]))return false;
                limited[a]=candidate[a];distance+=(candidate[a]-target[a])*(candidate[a]-target[a]);
            }
            if(!std::isfinite(distance)||distance<.0001f*units*units||!query(target,limited,units,user))return false;
            float along=0,perpendicular=0;
            for(unsigned a=0;a<3;++a){
                if(!std::isfinite(limited[a]))return false;
                along+=(limited[a]-target[a])*(candidate[a]-target[a]);
            }
            along/=distance;
            if(!std::isfinite(along)||along<0||along>1.001f)return false;
            for(unsigned a=0;a<3;++a){
                const float delta=limited[a]-target[a]-(candidate[a]-target[a])*along;
                perpendicular+=delta*delta;
            }
            if(perpendicular>.0004f*units*units)return false;
            const float distanceFromTarget=std::sqrt(distance)*along;
            if(distanceFromTarget<.12f*units)return false;
            if(!found||distanceFromTarget>clearance){
                std::memcpy(best,limited,sizeof(best));clearance=distanceFromTarget;found=true;
            }
            // Prefer another proven shoulder/native eye to an eye inside the
            // actor's chest. A shorter valid eye still beats crossing a wall.
            return distanceFromTarget>=.30f*units;
        };
        if(!accept(eye)&&!accept(mirroredEye)&&!accept(nativeEye)&&ready)accept(previous);
        if(!found)return false;
        std::memcpy(eye,best,sizeof(best));std::memcpy(previous,best,sizeof(best));ready=true;
        return true;
    }
};
}
