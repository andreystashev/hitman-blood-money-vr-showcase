#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
namespace CaptivePose {
constexpr unsigned MaxBones=256;
struct V {float x=0,y=0,z=0;};
struct Q {float x=0,y=0,z=0,w=1;};
struct Local {Q q{};V p{};};
inline V Add(V a,V b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline V Sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline V Reflect(V v){return {-v.x,v.y,v.z};}
inline Q Reflect(Q q){return {q.x,-q.y,-q.z,q.w};}
inline Q Inverse(Q q){return {-q.x,-q.y,-q.z,q.w};}
inline Q Mul(Q a,Q b){return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
    a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};}
inline V Rotate(Q q,V v){const Q t=Mul(Mul(q,{v.x,v.y,v.z,0}),Inverse(q));return {t.x,t.y,t.z};}
inline float Dot(Q a,Q b){return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}
inline bool Valid(Local a){return std::isfinite(a.p.x)&&std::isfinite(a.p.y)&&std::isfinite(a.p.z)&&
    std::isfinite(Dot(a.q,a.q))&&std::fabs(Dot(a.q,a.q)-1)<.002f;}
inline Q Blend(Q a,Q b,float weight){if(Dot(a,b)<0)b={-b.x,-b.y,-b.z,-b.w};
    Q q{a.x+(b.x-a.x)*weight,a.y+(b.y-a.y)*weight,a.z+(b.z-a.z)*weight,a.w+(b.w-a.w)*weight};
    const float n=std::sqrt(Dot(q,q));return {q.x/n,q.y/n,q.z/n,q.w/n};}
inline bool World(const Local* local,const unsigned char* parents,unsigned count,Local* out){
    if(count<2||count>MaxBones)return false;out[0]={};
    for(unsigned i=1;i<count;++i){if(!Valid(local[i])||parents[i]>=i)return false;
        const Local parent=i==1?Local{}:out[parents[i]];
        out[i]={Mul(parent.q,local[i].q),Add(parent.p,Rotate(parent.q,local[i].p))};}
    return true;
}
// World placement owns horizontal root motion and yaw. Native paired clips
// can otherwise orbit the skinned model around a correctly placed collider.
// Retain gait height and tilt; leave every leg and arm channel untouched.
inline bool StabilizeRoot(Local& pose,Local bind){
    if(!Valid(pose)||!Valid(bind))return false;
    const Q delta=Mul(pose.q,Inverse(bind.q));const float n=std::hypot(delta.y,delta.w);
    if(n<.001f)return false;
    const Q twist{0,delta.y/n,0,delta.w/n};
    pose.q=Mul(Mul(Inverse(twist),delta),bind.q);
    pose.p.x=bind.p.x;pose.p.z=bind.p.z;return true;
}
// Copy only the native authored upper subtree. The pelvis, ground, legs and
// the actor's locomotion remain those of its current walking animation.
inline bool UpperBody(Local* pose,const Local* native,const unsigned char* parents,unsigned count,unsigned spine){
    if(count<2||count>MaxBones||spine<=1||spine>=count)return false;
    bool upper[MaxBones]{};
    for(unsigned i=1;i<count;++i){if(parents[i]>=i)return false;upper[i]=i==spine||upper[parents[i]];
        if(upper[i]&&!Valid(native[i]))return false;}
    for(unsigned i=1;i<count;++i)if(upper[i])pose[i]=native[i];return true;
}
// Map symmetric joints by their bind-space positions AND matching hierarchy.
// Transfer reflected animation deltas into each destination's own bind frame;
// left and right bones do not necessarily share local axes or joint numbering.
inline bool Mirror(const Local* local,const Local* bind,const unsigned char* parents,unsigned count,Local* out,unsigned left=0,unsigned right=0){
    Local rest[MaxBones]{},pose[MaxBones]{},target[MaxBones]{};unsigned map[MaxBones]{};bool paired[MaxBones]{};
    if(!World(bind,parents,count,rest)||!World(local,parents,count,pose))return false;
    map[1]=1;paired[1]=true;
    for(unsigned i=2;i<count;++i){float best=2.25f;unsigned match=0;
        const V reflected=Reflect(Sub(rest[i].p,rest[1].p));
        for(unsigned j=2;j<count;++j){if(parents[j]!=map[parents[i]])continue;
            const V d=Sub(Sub(rest[j].p,rest[1].p),reflected);const float distance=d.x*d.x+d.y*d.y+d.z*d.z;
            if(distance<best){best=distance;match=j;}}
        map[i]=match?match:i;paired[i]=match!=0;
    }
    for(unsigned i=2;i<count;++i)if(map[map[i]]!=i)paired[i]=false;
    for(unsigned i=2;i<count;++i)if(!paired[parents[i]])paired[i]=false;
    if(left&&right&&(left>=count||right>=count||!paired[left]||!paired[right]||map[left]!=right||map[right]!=left))return false;
    out[0]=local[0];
    for(unsigned i=1;i<count;++i){const unsigned src=map[i];
        if(!paired[i]){const Local parent=target[parents[i]];out[i]=local[i];
            target[i]={Mul(parent.q,local[i].q),Add(parent.p,Rotate(parent.q,local[i].p))};continue;}
        const Q delta=Mul(pose[src].q,Inverse(rest[src].q));
        target[i]={Mul(Reflect(delta),rest[i].q),Add(rest[i].p,Reflect(Sub(pose[src].p,rest[src].p)))};
        const Local parent=i==1?Local{}:target[parents[i]];
        out[i]={Mul(Inverse(parent.q),target[i].q),Rotate(Inverse(parent.q),Sub(target[i].p,parent.p))};
        if(!Valid(out[i]))return false;
    }
    return true;
}
struct Filter {
    std::uintptr_t model=0;
    std::uint32_t tick=0,clockTick=0,transitionTick=0;
    unsigned count=0,gait=0;
    bool wasIdle=false;
    Local pose[MaxBones]{},initial[MaxBones]{};

    bool Apply(std::uintptr_t who,std::uint32_t now,int owner,const Local* input,unsigned n,Local* output,
               bool idle=false,std::uint32_t wallClock=0,unsigned motion=0){
        if(!who||owner<0||owner>1||n<2||n>MaxBones)return false;
        for(unsigned i=1;i<n;++i)if(!Valid(input[i]))return false;
        const auto clock=wallClock?wallClock:now;
        const bool reset=model!=who||count!=n||clock-clockTick>250;
        if(reset){
            std::memcpy(pose,input,n*sizeof(Local));
            transitionTick=clock;
            wasIdle=idle;gait=motion;
        }else if(tick!=now){
            if(idle!=wasIdle||motion!=gait){
                std::memcpy(initial,pose,n*sizeof(Local));
                transitionTick=clock;
            }
            // Transition once between native clips. Filtering every walking
            // frame delays the feet behind the root throughout each stride.
            const float blend=std::min(1.f,float(clock-transitionTick)/90.f);
            const float ease=blend*blend*(3.f-2.f*blend);
            const float fade=1.f-std::exp(-float(clock-clockTick)/60.f);
            for(unsigned i=1;i<n;++i){
                if(idle&&clock-transitionTick>=200)continue;
                if(!idle&&blend>=1.f){pose[i]=input[i];continue;}
                const auto from=idle?pose[i]:initial[i];
                const float weight=idle?fade:ease;
                pose[i].q=Blend(from.q,input[i].q,weight);
                const auto movement=Sub(input[i].p,from.p);
                pose[i].p=Add(from.p,{movement.x*weight,movement.y*weight,movement.z*weight});
            }
            wasIdle=idle;gait=motion;
        }
        if(reset)std::memcpy(initial,input,n*sizeof(Local));
        if(reset||tick!=now)clockTick=clock;
        model=who;tick=now;count=n;
        std::memcpy(output,pose,n*sizeof(Local));
        output[0]=input[0];
        return true;
    }
};
}
