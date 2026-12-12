#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

// Rendered contact, independent of the shoulder-to-wrist anatomical segment.
// Queries use world units; the caller owns native thread/scene/held-item gates.
namespace HandContact {
struct Hit {float point[3]{},normal[3]{};bool captive=false;};
struct Pose {float position[3]{},rotation[9]{},forward[3]{},up[3]{};};
struct State {float position[3]{},pitch=0,setback=0;std::uint32_t tick=0;bool valid=false;};
inline float Dot(const float* a,const float* b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline float Distance(const float* a,const float* b){float d[3];for(int i=0;i<3;++i)d[i]=a[i]-b[i];return std::sqrt(Dot(d,d));}
inline bool Unit(float v[3]){const float n=std::sqrt(Dot(v,v));if(!std::isfinite(n)||n<1e-5f)return false;for(int i=0;i<3;++i)v[i]/=n;return true;}
inline void Rotate(float v[3],const float axis[3],float radians){
    const float c=std::cos(radians),s=std::sin(radians),d=Dot(axis,v)*(1-c);
    const float cross[3]{axis[1]*v[2]-axis[2]*v[1],axis[2]*v[0]-axis[0]*v[2],axis[0]*v[1]-axis[1]*v[0]};
    for(int i=0;i<3;++i)v[i]=v[i]*c+cross[i]*s+axis[i]*d;
}
// The native shield animation can disable the actor's broad-phase contact
// geometry. Keep a short, animated torso envelope for the free weapon only.
struct CaptiveBody {
    float basis[9]{},back[3]{};
    float units=0;

    static constexpr float chest[3]{.177f,.31f,.235f},waist[3]{.145f,.27f,.192f};
    void Coordinates(const float point[3],float lowered,const float radii[3],float local[3])const{
        float origin[3];
        for(unsigned a=0;a<3;++a)
            origin[a]=point[a]-back[a]+.17f*units*basis[a]+lowered*units*basis[3+a];
        for(unsigned a=0;a<3;++a)local[a]=Dot(origin,basis+3*a)/(radii[a]*units);
    }
    bool Contains(const float point[3])const{
        if(!std::isfinite(units)||units<=0)return false;
        float local[3]{};
        Coordinates(point,.15f,chest,local);
        if(Dot(local,local)<1.f)return true;
        Coordinates(point,.43f,waist,local);
        return Dot(local,local)<1.f;
    }
    bool Trace(const float start[3],const float end[3],Hit& output)const{
        if(!std::isfinite(units)||units<=0)return false;
        const auto part=[&](float lowered,const float radii[3],float& best,Hit& hit){
            float delta[3],local[3],travel[3];
            Coordinates(start,lowered,radii,local);
            for(unsigned a=0;a<3;++a)delta[a]=end[a]-start[a];
            for(unsigned a=0;a<3;++a)travel[a]=Dot(delta,basis+3*a)/(radii[a]*units);
            const float a=Dot(travel,travel),b=Dot(local,travel),c=Dot(local,local)-1;
            const float d=b*b-a*c;
            if(c<0||a<1e-8f||!std::isfinite(d)||d<0||b>=0)return;
            const float t=(-b-std::sqrt(d))/a;
            if(t<0||t>best)return;
            Hit next{};
            for(unsigned k=0;k<3;++k){
                next.point[k]=start[k]+delta[k]*t;
                for(unsigned j=0;j<3;++j)next.normal[k]+=basis[j*3+k]*(local[j]+travel[j]*t)/radii[j];
            }
            if(!Unit(next.normal))return;
            next.captive=true;best=t;hit=next;
        };
        float best=1;Hit hit{};
        part(.15f,chest,best,hit);
        part(.43f,waist,best,hit);
        if(!hit.captive)return false;
        output=hit;return true;
    }
};

// A supported firearm is one rigid visual assembly. Carry the already solved
// foregrip through the owner's wall correction instead of clipping each wrist
// independently and tearing the second hand off its authored socket.
inline bool FollowCorrection(const Pose& before,const Pose& after,Pose& support){
    for(unsigned i=0;i<9;++i)if(!std::isfinite(before.rotation[i])||!std::isfinite(after.rotation[i])||!std::isfinite(support.rotation[i]))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(before.position[i])||!std::isfinite(after.position[i])||!std::isfinite(support.position[i])||
       !std::isfinite(support.forward[i])||!std::isfinite(support.up[i]))return false;
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
        const float expected=i==j?1.f:0.f;
        if(std::fabs(Dot(before.rotation+i*3,before.rotation+j*3)-expected)>.025f||
           std::fabs(Dot(after.rotation+i*3,after.rotation+j*3)-expected)>.025f)return false;
    }
    const auto rotate=[&](float vector[3]){float local[3]{},result[3]{};
        for(unsigned i=0;i<3;++i)local[i]=Dot(vector,before.rotation+i*3);
        for(unsigned i=0;i<3;++i)for(unsigned a=0;a<3;++a)result[a]+=local[i]*after.rotation[i*3+a];
        std::memcpy(vector,result,sizeof(result));};
    Pose corrected=support;
    for(unsigned i=0;i<3;++i)corrected.position[i]-=before.position[i];
    rotate(corrected.position);for(unsigned i=0;i<3;++i)corrected.position[i]+=after.position[i];
    for(unsigned i=0;i<3;++i)rotate(corrected.rotation+i*3);
    rotate(corrected.forward);rotate(corrected.up);support=corrected;return true;
}

template<class Query> bool Apply(State& state,Pose& pose,float units,float barrelReach,std::uint32_t now,Query query,
                                 const float* shoulder=nullptr,const float* toolOffset=nullptr,bool besideCaptive=false,const CaptiveBody* captiveBody=nullptr){
    if(!std::isfinite(units)||units<=0||!std::isfinite(barrelReach)||barrelReach<0||barrelReach>units*1.5f)return false;
    for(const float v:pose.position)if(!std::isfinite(v))return false;
    for(const float v:pose.rotation)if(!std::isfinite(v))return false;
    const Pose original=pose;const float margin=.015f*units;
    const bool fresh=state.valid&&now-state.tick<=100&&Distance(state.position,pose.position)<=1.5f*units;
    bool changed=false;
    // Sweep actual wrist movement. A table below a raised hand is not an
    // obstruction merely because its shoulder happens to be behind its edge.
    if(fresh&&Distance(state.position,pose.position)>.0001f*units){
        Hit hit{};
        if(query(state.position,pose.position,hit)&&Unit(hit.normal)){
            float safe[3],slide[3],delta[3];for(int i=0;i<3;++i){safe[i]=hit.point[i]+hit.normal[i]*margin;delta[i]=pose.position[i]-hit.point[i];}
            const float correction=std::min(0.f,Dot(delta,hit.normal)-margin);
            for(int i=0;i<3;++i)slide[i]=pose.position[i]-hit.normal[i]*correction;
            Hit second{};
            if(Distance(safe,slide)>.0001f*units&&query(safe,slide,second)){
                if(Unit(second.normal))for(int i=0;i<3;++i)safe[i]=second.point[i]+second.normal[i]*margin;
            }else std::memcpy(safe,slide,sizeof(safe));
            std::memcpy(pose.position,safe,sizeof(safe));changed=true;
        }
    }
    if(besideCaptive&&barrelReach>0&&shoulder&&(!captiveBody||captiveBody->Contains(pose.position))){
        // The captive may move into a stationary wrist during hand steering.
        // Resolve an embedded wrist directly against the two torso volumes.
        // The stage trace can encounter another object before reaching them.
        Hit hit{};
        bool contact=false;
        if(captiveBody){
            contact=captiveBody->Trace(shoulder,pose.position,hit);
            if(!contact){
                // When shoulder and wrist both start inside, use a point
                // just behind the captive at the wrist's own height.
                float behind[3];
                for(unsigned a=0;a<3;++a)behind[a]=pose.position[a]+.45f*units*captiveBody->basis[a];
                contact=captiveBody->Trace(behind,pose.position,hit);
            }
        }else contact=query(shoulder,pose.position,hit)&&hit.captive;
        if(contact&&Unit(hit.normal)){
            for(unsigned a=0;a<3;++a)pose.position[a]=hit.point[a]+hit.normal[a]*margin;
            changed=true;
        }
    }
    if(barrelReach==0&&shoulder&&!fresh){
        // Reacquiring tracking can put the first wrist sample beyond a wall.
        // Ignore horizontal surfaces here so a hand over a table stays free.
        Hit hit{};
        if(query(shoulder,pose.position,hit)&&Unit(hit.normal)&&std::fabs(hit.normal[1])<.65f){
            for(unsigned a=0;a<3;++a)pose.position[a]=hit.point[a]+hit.normal[a]*margin;
            changed=true;
        }
    }
    if(barrelReach==0&&shoulder){
        const auto stopTip=[&](const float offset[3],float clearance){
            float direction[]{offset[0],offset[1],offset[2]};
            if(!Unit(direction))return;
            float tip[3];
            for(unsigned a=0;a<3;++a)tip[a]=pose.position[a]+offset[a]+direction[a]*clearance;
            Hit hit{};
            if(query(pose.position,tip,hit)&&Unit(hit.normal)){
                float overlap[3];
                for(unsigned a=0;a<3;++a)overlap[a]=tip[a]-hit.point[a];
                const float push=std::max(0.f,margin-Dot(overlap,hit.normal));
                for(unsigned a=0;a<3;++a)pose.position[a]+=hit.normal[a]*push;
                changed=changed||push>0;
            }
        };
        if(toolOffset)stopTip(toolOffset,margin);
        const float length=(toolOffset?.09f:.13f)*units;
        float fingers[3];
        for(unsigned a=0;a<3;++a)fingers[a]=pose.rotation[6+a]*length+pose.rotation[a]*.018f*units;
        stopTip(fingers,margin);
    }
    float wrist[3];std::memcpy(wrist,pose.position,sizeof(wrist));
    float axis[3]{},forward[3];std::memcpy(forward,pose.forward,sizeof(forward));
    if(besideCaptive&&barrelReach>0&&Unit(forward)){
        float tip[3]{};
        for(unsigned a=0;a<3;++a)tip[a]=wrist[a]+forward[a]*(barrelReach+margin);
        Hit hit{};
        const float stop=query(wrist,tip,hit)?
            std::max(0.f,barrelReach+margin-Distance(wrist,hit.point)):0;
        const float elapsed=float(std::min(now-state.tick,50u))*.001f;
        const float retained=fresh?state.setback*std::exp(-17.f*elapsed):0;
        state.setback=std::max(stop,retained>.002f*units?retained:0.f);
        for(unsigned a=0;a<3;++a)pose.position[a]=wrist[a]-forward[a]*state.setback;
        state.pitch=0;
        changed=changed||state.setback>0;
    }else if(barrelReach>0&&Unit(forward)){
        const float span=barrelReach+margin;
        const float decay=fresh?std::exp(-17.f*std::min(.05f,float(now-state.tick)*.001f)):0;
        float setback=state.setback*decay;
        float pitch=state.pitch*decay;
        axis[0]=-forward[2];axis[2]=forward[0];
        const bool canLift=Unit(axis);
        const auto blocked=[&](float tilt,Hit& hit){
            float ray[3],tip[3];std::memcpy(ray,forward,sizeof(ray));
            if(tilt>0)Rotate(ray,axis,tilt);
            for(unsigned a=0;a<3;++a)tip[a]=wrist[a]+ray[a]*span;
            return query(wrist,tip,hit);
        };
        Hit impact{};
        if(blocked(0,impact)){
            pitch=0;
            if(canLift&&!impact.captive&&impact.normal[1]>.72f&&forward[1]<0){
                // Solve for clearance above the tabletop and check the result
                // with one additional ray. A wall uses retraction with stable aim.
                const float target=std::clamp((impact.point[1]+margin-wrist[1])/span,-1.f,1.f);
                const float lift=std::asin(target)-std::asin(std::clamp(forward[1],-1.f,1.f));
                Hit above{};
                if(lift>0&&lift<=.35f&&!blocked(lift,above))pitch=lift;
            }
            if(pitch==0)setback=std::max(setback,span-Distance(wrist,impact.point));
        }
        state.pitch=canLift&&pitch>.0005f?pitch:0;
        state.setback=setback>.0015f*units?setback:0;
        for(unsigned a=0;a<3;++a)pose.position[a]=wrist[a]-forward[a]*state.setback;
        if(state.pitch>0){
            for(unsigned i=0;i<3;++i)Rotate(pose.rotation+i*3,axis,state.pitch);
            Rotate(pose.forward,axis,state.pitch);Rotate(pose.up,axis,state.pitch);
        }
        changed=changed||state.setback>0||state.pitch>0;
    }else state.pitch=state.setback=0;
    // Sweep from last frame's wrist contact. Feeding barrel retraction
    // back into the next sweep would create a new collision at rest.
    std::memcpy(state.position,wrist,sizeof(state.position));state.tick=now;state.valid=true;
    // Transactional invalid values cannot enter a persistent contact state.
    for(const float v:pose.position)if(!std::isfinite(v)){pose=original;state={};return false;}
    return changed;
}
}
