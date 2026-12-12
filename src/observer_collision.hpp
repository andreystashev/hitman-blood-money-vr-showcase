#pragma once
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <cstring>
namespace ObserverCollision {
struct Hit {bool valid=false,hit=false;float fraction=1;};
// ChkLineColi's boolean reports the hit. Static world triangles may have
// ColiRef=0; only dynamic-object exclusion needs that optional reference.
inline Hit NativeSegment(bool collision,float fraction,const float point[3],const float start[3],const float end[3]){
    if(!collision)return {true,false,1};
    if(!std::isfinite(fraction)||fraction<0||fraction>1)return {};
    float along=0,length=0;
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(point[a])||!std::isfinite(start[a])||!std::isfinite(end[a]))return {};
        const float delta=end[a]-start[a];length+=delta*delta;along+=(point[a]-start[a])*delta;
    }
    if(!std::isfinite(length)||length<.0001f)return {};
    along/=length;
    if(!std::isfinite(along)||along<-.001f||along>1.001f)return {};
    return {true,true,std::clamp(along,0.f,1.f)};
}
// Nine parallel segments approximate a small eye volume, including the near
// plane margin. Failed queries never authorize a view beyond a wall.
template<class Sweep>bool Limit(const float target[3],float eye[3],float units,Sweep sweep){
    if(!std::isfinite(units)||units<=0)return false;
    float distance=0;for(unsigned a=0;a<3;++a){if(!std::isfinite(target[a])||!std::isfinite(eye[a]))return false;
        distance+=(eye[a]-target[a])*(eye[a]-target[a]);}
    distance=std::sqrt(distance);if(distance<.12f*units)return false;
    const float horizontal=std::hypot(eye[0]-target[0],eye[2]-target[2]);if(horizontal<.01f)return false;
    const float right[3]{(eye[2]-target[2])/horizontal,0,-(eye[0]-target[0])/horizontal};
    float fraction=1;
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y){float start[3],end[3];
        for(unsigned a=0;a<3;++a){const float offset=.10f*units*(right[a]*x+(a==1?float(y):0));
            start[a]=target[a]+offset;end[a]=eye[a]+offset;}
        const auto hit=sweep(start,end);if(!hit.valid)return false;
        if(hit.hit){if(!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1)return false;
            fraction=std::min(fraction,std::max(0.f,hit.fraction-.15f*units/distance));}
    }
    if(fraction*distance<.12f*units)return false;
    for(unsigned a=0;a<3;++a)eye[a]=target[a]+(eye[a]-target[a])*fraction;
    return true;
}
// A query failure is not an instruction to leave the observer camera. Keep
// the last clearance, shorten immediately at a wall and recover gradually.
// One result per frame also keeps repeated camera copies/both eyes coherent.
struct Stable {
    std::uintptr_t player=0,scene=0;std::uint32_t reference=0,frame=0,tick=0;
    float fraction=1;bool sampled=false;
    void Reset(){*this={};}
    using Query=bool(*)(const float*,float*,float,void*);
    bool Apply(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,std::uint32_t generation,
               std::uint32_t now,const float target[3],float eye[3],float units,Query query,void* user){
        if(!who||!level||!zero||!query||!std::isfinite(units)||units<=0)return false;
        if(player!=who||scene!=level||reference!=zero){Reset();player=who;scene=level;reference=zero;}
        float distance=0;
        for(unsigned a=0;a<3;++a){if(!std::isfinite(target[a])||!std::isfinite(eye[a]))return false;
            distance+=(eye[a]-target[a])*(eye[a]-target[a]);}
        if(!std::isfinite(distance)||distance<.0001f)return false;
        if(!sampled||frame!=generation){
            float limited[3];std::memcpy(limited,eye,sizeof(limited));
            if(query(target,limited,units,user)){
                float along=0;for(unsigned a=0;a<3;++a)along+=(limited[a]-target[a])*(eye[a]-target[a]);
                const float wanted=along/distance;
                if(std::isfinite(wanted)&&wanted>=0&&wanted<=1.001f){
                    const float step=sampled?std::min(now-tick,50u)*.0015f:1.f;
                    fraction=std::min(std::clamp(wanted,0.f,1.f),fraction+step);
                }
            }
            sampled=true;frame=generation;tick=now;
        }
        for(unsigned a=0;a<3;++a)eye[a]=target[a]+(eye[a]-target[a])*fraction;
        return true;
    }
};
}
