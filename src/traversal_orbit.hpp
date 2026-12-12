#pragma once
#include "observer_collision.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace TraversalObserver {
// Keep a semantic orbit slot while it remains usable. World points are never
// borrowed from a previous render generation: even the retained slot is probed
// again as the actor, elevator or surrounding geometry moves.
struct Orbit {
    using Probe=ObserverCollision::Hit(*)(const float*,const float*,void*);
    int selected=-1;
    void Reset(){*this={};}
    bool Apply(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,unsigned view,unsigned motion,
               std::uint32_t generation,std::uint32_t now,const float focus[3],const float nativeEye[3],
               const float candidates[][3],unsigned count,float units,Probe probe,void* user,float chosen[3]){
        if(!who||!level||!zero||!probe||!focus||!nativeEye||!candidates||!count||!chosen||
           !std::isfinite(units)||units<=0||!Finite(focus)||!Finite(nativeEye))return false;
        if(player!=who||scene!=level||reference!=zero||preset!=view||movement!=motion){
            Reset();player=who;scene=level;reference=zero;preset=view;movement=motion;
        }
        // Both eyes and repeated Root copies consume the first result of this
        // render generation, including a refusal, without extra world queries.
        if(cached&&frame==generation){if(accepted)std::memmove(chosen,eye,sizeof(eye));return accepted;}
        cached=true;frame=generation;accepted=false;
        const int previous=selected;
        if(previous>=0&&static_cast<unsigned>(previous)<count&&
           Clear(focus,nativeEye,candidates[previous],units,probe,user))return Accept(previous,candidates[previous],chosen);
        selected=-1;
        const double moved=Distance2(focus,failedFocus),threshold=.10*units;
        if(previous<0&&failedScan&&now-failedTick<120&&moved<=threshold*threshold)return false;
        for(unsigned i=0;i<count;++i){
            if(previous>=0&&i==static_cast<unsigned>(previous))continue;
            if(Clear(focus,nativeEye,candidates[i],units,probe,user))return Accept(static_cast<int>(i),candidates[i],chosen);
        }
        failedScan=true;failedTick=now;std::memcpy(failedFocus,focus,sizeof(failedFocus));return false;
    }
private:
    std::uintptr_t player=0,scene=0;
    std::uint32_t reference=0,frame=0,failedTick=0;
    unsigned preset=0,movement=0;
    bool cached=false,accepted=false,failedScan=false;
    float eye[3]{},failedFocus[3]{};
    static bool Finite(const float value[3]){
        return std::isfinite(value[0])&&std::isfinite(value[1])&&std::isfinite(value[2]);
    }
    static double Distance2(const float a[3],const float b[3]){
        double distance=0;for(unsigned axis=0;axis<3;++axis){const double delta=double(a[axis])-b[axis];distance+=delta*delta;}return distance;
    }
    static bool Segment(const float start[3],const float end[3],Probe probe,void* user){
        if(!Finite(start)||!Finite(end))return false;
        const auto hit=probe(start,end,user);
        return hit.valid&&std::isfinite(hit.fraction)&&hit.fraction>=0&&hit.fraction<=1&&(!hit.hit||hit.fraction>=.999f);
    }
    static bool Clear(const float focus[3],const float nativeEye[3],const float candidate[3],float units,Probe probe,void* user){
        if(!Finite(candidate))return false;
        const double distance=std::sqrt(Distance2(candidate,focus));
        if(distance<.45*units)return false;
        const double skip=.01*units;
        if(Distance2(nativeEye,candidate)>=skip*skip&&!Segment(nativeEye,candidate,probe,user))return false;
        // The actor/look target can be close to the wall. End the sight ray
        // before reaching its chest, rather than requiring that point to clear.
        float sight[3];const double margin=.35*units/distance;
        for(unsigned axis=0;axis<3;++axis)sight[axis]=float(double(focus[axis])+(double(candidate[axis])-focus[axis])*margin);
        if(!Segment(candidate,sight,probe,user))return false;
        // A clear central ray is insufficient when the final eye sits inside
        // a wall or its near plane crosses a corner. Check the whole endpoint.
        for(unsigned axis=0;axis<3;++axis)for(int sign=-1;sign<=1;sign+=2){
            float edge[3];std::memcpy(edge,candidate,sizeof(edge));edge[axis]+=float(sign)*.13f*units;
            if(!Segment(candidate,edge,probe,user))return false;
        }
        return true;
    }
    bool Accept(int index,const float candidate[3],float chosen[3]){
        selected=index;accepted=true;failedScan=false;
        std::memcpy(eye,candidate,sizeof(eye));std::memmove(chosen,eye,sizeof(eye));return true;
    }
};
}
