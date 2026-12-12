#pragma once
#include "game_address.hpp"
#include "gameplay_camera.hpp"
#include <cmath>
#include "math.hpp"
#include "vr_math.hpp"

namespace FinisherView {
template<class Reader>
std::uintptr_t Action(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    std::uintptr_t manager=0,action=0;
    if(!player||!read(player+0x17C,manager)||!manager||!read(manager+4,action)||
       !NativeMeleeAction::Finisher(exe,player,action,read))return 0;
    // Exact action ownership is authoritative. Garrote +0C is the victim,
    // so the ordinary camera's generic +0C owner test rejects a real attack.
    (void)data;return action;
}
template<class Reader>
std::uintptr_t Traversal(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Reader read){
    if(NativeCloset::Observation(exe,data,player,read))return 0;
    std::uintptr_t manager=0,action=0,table=0,owner=0;
    if(player&&read(player+0x17C,manager)&&manager&&read(manager+4,action)&&
       (NativeMeleeAction::Owned(exe,player,action,read)||GameplayCamera::OwnsPickLock(player,action,read)))return 0;
    if(GameplayCamera::NativeTraversalAllowed(exe,data,player,read))return player;
    std::uintptr_t control=0,camera=0,owned=0,current=0,expected=0,controllerTable=0;int mode=0;
    unsigned char ready=0,active=0;std::uint32_t flags=1;
    if(player&&read(player+0xB50,control)&&control&&read(control,controllerTable)&&controllerTable==GameAddress::At(exe,0x38D99C)&&
       read(control+0xD0,mode)&&(mode==4||mode==5)&&read(control+0x21,ready)&&ready==5&&
       read(control+0xC4,active)&&active&&read(data+0x6978,camera)&&camera&&
       read(control+0x24,owned)&&owned==camera&&read(control+0x98,current)&&current&&
       read(control+0xA8,expected)&&current==expected&&read(camera+0x2C,flags)&&
       (flags&0x04000001u)==0x04000000u)return player;
    // RTTI: ZHitmanActionBalconyJump, constructor 60B170 stores player at +0C.
    if(player&&read(player+0x17C,manager)&&manager&&read(manager+4,action)&&action&&
       read(action,table)&&table==GameAddress::At(exe,0x39275C)&&read(action+0x0C,owner)&&owner==player)return action;
    return 0;
}
// Same mask as native 5EB302 for third-person primitives; do not also draw FPS-only arms.
inline bool HidePrimitive(unsigned flags,bool part){return part&&!(flags&1u);}
struct Blend {
    std::uintptr_t player=0,scene=0,action=0;
    std::uint32_t reference=0,frame=0,tick=0;
    float amount=0;
    void Reset(){*this={};}
    float Update(std::uintptr_t who,std::uintptr_t level,std::uint32_t zero,
                 std::uintptr_t currentAction,std::uint32_t generation,std::uint32_t now){
        if(!who||!zero){Reset();return 0;}
        if(player!=who||scene!=level||reference!=zero||
           (currentAction&&action&&currentAction!=action)){
            Reset();player=who;scene=level;reference=zero;tick=now;
        }
        if(frame==generation)return amount; // Same amount for both eyes/camera copies.
        const auto elapsed=now-tick;tick=now;frame=generation;
        if(currentAction)action=currentAction;
        // A menu/pause gap must not leave a stale shoulder view on return.
        if(elapsed>250){amount=0;return amount;}
        const float step=(elapsed>50?50:elapsed)/180.f;
        amount=currentAction?std::fmin(1.f,amount+step):std::fmax(0.f,amount-step);
        if(!currentAction&&amount==0)action=0;
        return amount;
    }
};
// Entry heading is fixed; follow actor translation without inheriting native
// camera orbit/head animation. Look at chest/action centre, keeping world up.
struct Focus {
    bool ready=false;std::uintptr_t player=0;std::uint32_t reference=0;
    float forward[3]{},side[3]{};
    void Reset(){*this={};}
    using Limit=bool(*)(const float*,float*,float,void*);
    bool Apply(std::uintptr_t who,std::uint32_t zero,const float actor[3],float units,
               float amount,float back,float right,float up,float view[12],const float* actorHeading=nullptr,Limit limit=nullptr,void* user=nullptr){
        if(!who||!zero||!std::isfinite(units)||units<=0||!std::isfinite(amount)||amount<=0||amount>1||
           !std::isfinite(back)||back<.2f||back>3||!std::isfinite(right)||std::fabs(right)>2||
           !std::isfinite(up)||std::fabs(up)>1)return false;
        for(int a=0;a<3;++a)if(!std::isfinite(actor[a]))return false;
        if(!ready||player!=who||reference!=zero){
            const auto heading=actorHeading?actorHeading:view;
            const float length=std::hypot(heading[0],heading[2]);if(!std::isfinite(length)||length<.01f)return false;
            forward[0]=heading[0]/length;forward[2]=heading[2]/length;
            side[0]=forward[2];side[2]=-forward[0];player=who;reference=zero;ready=true;
        }
        float eye[3]{},target[3]{},f[3]{};
        for(int a=0;a<3;++a){eye[a]=actor[a]+units*(-back*forward[a]+right*side[a]+(a==1?1.7f+up:0));
            target[a]=actor[a]+units*(.3f*forward[a]+(a==1?1.05f:0));}
        if(limit&&!limit(target,eye,units,user)){
            // Prefer the other shoulder to crossing a nearby wall.
            for(unsigned a=0;a<3;++a)eye[a]=actor[a]+units*(-back*forward[a]-right*side[a]+(a==1?1.7f+up:0));
            if(!limit(target,eye,units,user))return false;
        }
        for(int a=0;a<3;++a){view[9+a]+=(eye[a]-view[9+a])*amount;f[a]=target[a]-view[9+a];}
        float length=std::sqrt(f[0]*f[0]+f[1]*f[1]+f[2]*f[2]);if(length<.01f||!std::isfinite(length))return false;
        for(int a=0;a<3;++a)f[a]=view[a]*(1-amount)+f[a]/length*amount;
        length=std::sqrt(f[0]*f[0]+f[1]*f[1]+f[2]*f[2]);if(length<.01f)return false;
        for(float& value:f)value/=length;
        const float horizontal=std::hypot(f[0],f[2]);if(horizontal<.01f)return false;
        const float r[3]{f[2]/horizontal,0,-f[0]/horizontal};
        const float u[3]{f[1]*r[2],f[2]*r[0]-f[0]*r[2],-f[1]*r[0]};
        for(int a=0;a<3;++a){view[a]=f[a];view[3+a]=u[a];view[6+a]=r[a];}return true;
    }
};
inline void TrackingRotation(const float gameplay[3][3],const float entryRelative[3][3],float amount,float out[3][3]){
    float a[4]{},b[4]{},q[4]{};RotationQuaternion(gameplay,a);RotationQuaternion(entryRelative,b);
    float dot=0,norm=0;for(unsigned i=0;i<4;++i)dot+=a[i]*b[i];
    for(unsigned i=0;i<4;++i){q[i]=a[i]*(1-amount)+b[i]*amount*(dot<0?-1.f:1.f);norm+=q[i]*q[i];}
    norm=std::sqrt(norm);for(float& value:q)value/=norm;
    const float x=q[0],y=q[1],z=q[2],w=q[3];
    const float result[3][3]{{1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)},
        {2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)},
        {2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)}};
    std::memcpy(out,result,sizeof(result));
}
inline bool Offset(float position[3],const float heading[9],float units,float amount,
                   float back,float right,float up){
    if(!std::isfinite(units)||units<=0||!std::isfinite(amount)||amount<0||amount>1||
       !std::isfinite(back)||back<0||back>.8f||!std::isfinite(right)||std::fabs(right)>.4f||
       !std::isfinite(up)||std::fabs(up)>.3f)return false;
    const float length=std::hypot(heading[0],heading[2]);
    if(!std::isfinite(length)||length<.01f)return false;
    const float forward[3]{heading[0]/length,0,heading[2]/length};
    const float side[3]{forward[2],0,-forward[0]};
    float next[3];
    for(int i=0;i<3;++i){next[i]=position[i]+units*amount*(-back*forward[i]+right*side[i]+(i==1?up:0));
        if(!std::isfinite(next[i]))return false;}
    for(int i=0;i<3;++i)position[i]=next[i];
    return true;
}
}
