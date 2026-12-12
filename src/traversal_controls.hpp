#pragma once
#include "native_traversal_movement.hpp"
#include <cmath>

namespace TraversalControls {
// Snap the whole lateral sector before either the keyboard or the native
// solver reads it. Near-diagonals cannot also emit Forward/Backward.
inline void SnapStick(float (&stick)[2]){
    const float x=stick[0],y=stick[1];
    stick[0]=stick[1]=0;
    if(!std::isfinite(x)||!std::isfinite(y)||x*x+y*y<.32f*.32f)return;
    if(std::fabs(x)>=.85f*std::fabs(y))stick[0]=std::copysign(1.f,x);
    else stick[1]=std::copysign(1.f,y);
}
// The two native solvers consume authored movement bits, with opposite
// tangent signs for ledges and wall hugs. Vertical is a separate command.
constexpr unsigned DirectionBits=0x1D;
constexpr unsigned SideBits(NativeTraversalMovement::Kind kind,bool along){
    return (along==(kind==NativeTraversalMovement::Kind::Ledge))?8u:16u;
}
inline bool WallHugHeading(unsigned direction,const float (&tangent)[3],const float (&requested)[3],float (&aligned)[3]){
    if(!(direction&0x18u))return false;
    const float axisLength=std::hypot(tangent[0],tangent[1],tangent[2]);
    const float speed=std::hypot(requested[0],requested[1],requested[2]);
    if(!std::isfinite(axisLength)||axisLength<.1f||!std::isfinite(speed))return false;
    const bool along=(direction&SideBits(NativeTraversalMovement::Kind::WallHug,true))!=0;
    const float scale=(along?1.f:-1.f)*(speed>=.1f?speed:1.f)/axisLength;
    for(unsigned i=0;i<3;++i)aligned[i]=tangent[i]*scale;
    return true;
}
// A side input that mounted the ledge faces back toward the pipe after the
// actor turns. A fresh neutral or a different direction rearms the return.
struct PipeArrival {
    std::uintptr_t owner=0,guide=0,previous=0;
    unsigned towardPipe=0;
    bool resolved=false;
    unsigned Filter(unsigned direction,bool fresh,bool neutral){
        if(!fresh)return towardPipe?0:direction;
        if(direction&towardPipe)return 0;
        if(direction||neutral)towardPipe=0;
        return direction;
    }
};
struct NativeAxes {
    unsigned Direction(NativeTraversalMovement::Kind kind,const float stick[2],
                       const float tangent[3],const float bodyRight[3],int endpoint=0)const{
        float snapped[]{stick[0],stick[1]};SnapStick(snapped);
        if(!snapped[0])return snapped[1]>0?1u:snapped[1]<0?5u:0u;
        const float lateral=tangent[0]*bodyRight[0]+tangent[2]*bodyRight[2];
        if(!std::isfinite(lateral)||std::fabs(lateral)<.1f)return 0;
        const bool along=snapped[0]*lateral>0;
        const bool ledge=kind==NativeTraversalMovement::Kind::Ledge;
        const unsigned horizontal=SideBits(kind,along);
        // Native ledges have separate sidestep and diagonal-down clips.
        // Keep the direction bit at the end so the native guide search still
        // gets first chance to traverse to a neighboring ledge or wall hug.
        return horizontal|(ledge&&endpoint==(along?1:-1)?5u:0u);
    }
};
// Native ledge/wall-hug Move reads left/right status bits directly in its
// authored edge frame. Rotating the full stick would turn climb/drop into
// sideways motion. Only choose the horizontal sign from the observer before
// headset look rotation; keep the previous sign when viewing an edge end-on.
struct Axes {
    std::uintptr_t player=0,scene=0;
    std::uint32_t reference=0;
    float horizontal=1;
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    void Apply(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,
               NativeTraversalMovement::Kind kind,bool observer,float yaw,float stick[2]){
        if(player!=who||scene!=level||reference!=zero){*this={};player=who;scene=level;reference=zero;}
        if(movement!=kind){movement=kind;horizontal=1;}
        if(!who||!level||!zero||!NativeTraversalMovement::Lateral(kind))return;
        if(observer&&std::isfinite(yaw)){
            const float facing=std::cos(yaw);
            if(std::fabs(facing)>.2f)horizontal=facing<0?-1.f:1.f;
        }
        if(std::isfinite(stick[0]))stick[0]*=horizontal;
    }
};
}
