#pragma once
#include <cmath>
#include <cstring>
#include <cstdint>
#include "tracking_reference.hpp"
// Camera reads the character's eye point and horizontal native camera heading, excluding
// the native camera's accumulated recoil pitch/roll and orbit offset.
inline bool BuildCameraAnchor(const float body[9],const float eye[3],float basis[9],float position[3]) {
    for(unsigned i=0;i<9;++i)if(!std::isfinite(body[i]))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(eye[i]))return false;
    float fx=-body[8],fz=body[6]; // Reconstruct forward from horizontal right.
    float length=std::hypot(fx,fz);
    if(length<.25f){fx=body[0];fz=body[2];length=std::hypot(fx,fz);}
    if(!std::isfinite(length)||length<.25f)return false;
    // Glacier's right-handed camera rows have R=(F.z,0,-F.x).
    const float next[9]={fx/length,0,fz/length,0,1,0,fz/length,0,-fx/length};
    std::memcpy(basis,next,sizeof(next));std::memcpy(position,eye,3*sizeof(float));return true;
}
// ZGEOM::GetRoot (4E6990) reads actor+4. Native GetRootMat/GetPos
// (4325E0/4319F0) compose these local transforms through parent+50h;
// 429130 uses Glacier's reversed X/Z matrix rows. Model bone zero is an
// animation buffer and is not an actor world transform during authored actions.
template<class Reader> bool ReadActorWorldRoot(std::uintptr_t player,Reader read,
    float basis[9],float position[3],bool requireHorizontal=true) {
    std::uintptr_t geometry=0,visited[32]{};
    if(!player||!read(player+4,geometry)||!geometry)return false;
    float root[9]{0,0,1,0,1,0,1,0,0},point[3]{};
    unsigned depth=0;
    while(geometry){
        if(depth==32)return false;
        for(unsigned i=0;i<depth;++i)if(visited[i]==geometry)return false;
        visited[depth++]=geometry;
        float local[9]{},translation[3]{};std::uintptr_t parent=0;
        if(!read(geometry,local)||!read(geometry+0x24,translation)||!read(geometry+0x50,parent))return false;
        for(float v:local)if(!std::isfinite(v)||std::fabs(v)>4)return false;
        for(float v:translation)if(!std::isfinite(v))return false;
        const auto transform=[&](float vector[3]){
            float next[3]{};for(unsigned a=0;a<3;++a)
                next[a]=vector[0]*local[6+a]+vector[1]*local[3+a]+vector[2]*local[a];
            std::memcpy(vector,next,sizeof(next));
        };
        for(unsigned row=0;row<9;row+=3)transform(root+row);
        transform(point);for(unsigned a=0;a<3;++a)point[a]+=translation[a];
        geometry=parent;
    }
    for(float v:point)if(!std::isfinite(v))return false;
    if(!std::isfinite(root[0])||!std::isfinite(root[2])||
       (requireHorizontal&&std::hypot(root[0],root[2])<.25f))return false;
    std::memcpy(basis,root,sizeof(root));std::memcpy(position,point,sizeof(point));return true;
}

// Entry without a published eye view can still use the actor's world floor.
template<class Reader> bool NativeActionCameraAnchor(std::uintptr_t player,Reader read,
    const float nativeBasis[9],float units,float basis[9],float position[3],bool requireHorizontal=true) {
    float root[9]{},ground[3]{};
    if(!std::isfinite(units)||units<=0||!ReadActorWorldRoot(player,read,root,ground,requireHorizontal))return false;
    ground[1]+=TrackingReference::EyeReferenceMeters*units;
    return BuildCameraAnchor(nativeBasis,ground,basis,position);
}

// Render-thread cache of the last normal player view. Native actions change
// their orbit camera and suspend hands/room-scale publication; neither should
// change the user's tracking space. Only horizontal character-root turning
// changes the cached heading; head animation and camera orbit never do.
struct NativeActionView {
    std::uintptr_t player=0;
    std::uint32_t reference=0,liveTick=0;
    float basis[9]{},position[3]{},origin[3]{},eyeDrop=0;
    float rootPosition[3]{},rootYaw=0;
    void Reset(){*this={};}
    bool NearRoot(const float (&point)[3],float units)const{
        float distance=0;
        for(unsigned a=0;a<3;++a){const float delta=point[a]-rootPosition[a];distance+=delta*delta;}
        return std::isfinite(distance)&&distance<=4*units*units;
    }
    bool Recenter(std::uintptr_t who,std::uint32_t zero){
        if(!who||who!=player||!reference||!zero)return false;
        reference=zero;liveTick=0;std::memset(origin,0,sizeof(origin));return true;
    }
    template<class Reader> bool Remember(std::uintptr_t who,std::uint32_t zero,Reader read,
        const float view[12],const float tracking[3],float drop,std::uint32_t observed=0,bool requireHorizontal=true){
        float root[9]{},point[3]{};
        if(!zero||!ReadActorWorldRoot(who,read,root,point,requireHorizontal))return false;
        return RememberRoot(who,zero,view,tracking,drop,observed,root,point);
    }
    bool RememberRoot(std::uintptr_t who,std::uint32_t zero,const float view[12],const float tracking[3],
        float drop,std::uint32_t observed,const float (&root)[9],const float (&point)[3]){
        if(!who||!zero)return false;
        for(unsigned i=0;i<12;++i)if(!std::isfinite(view[i]))return false;
        player=who;reference=zero;liveTick=observed;std::memcpy(basis,view,sizeof(basis));
        std::memcpy(position,view+9,sizeof(position));std::memcpy(rootPosition,point,sizeof(point));
        std::memcpy(origin,tracking,sizeof(origin));eyeDrop=drop;rootYaw=std::atan2(root[0],root[2]);return true;
    }
    // Keep head tracking and world motion during a brief publication gap.
    // The lease is measured from the shared pose, never from a reused frame.
    template<class Reader> bool BridgeGap(std::uintptr_t who,std::uint32_t zero,std::uint32_t now,Reader read,
        float units,float output[12],float tracking[3],float& drop){
        return liveTick&&now-liveTick<=180&&Apply(who,zero,read,units,output,tracking,drop);
    }
    template<class Reader> bool Apply(std::uintptr_t who,std::uint32_t zero,Reader read,float units,
        float output[12],float tracking[3],float& drop,bool followHeading=true) {
        if(!who||who!=player||zero!=reference||!reference||!std::isfinite(units)||units<=0)return false;
        float root[9]{},point[3]{};
        if(ReadActorWorldRoot(who,read,root,point,followHeading)){
            const float yaw=std::atan2(root[0],root[2]);
            // During outfit/model replacement a transient transform must not
            // teleport the viewer. Keep the last eye pose until the root is
            // coherent again; scene/reference changes clear this cache.
            if(NearRoot(point,units)){
                if(followHeading){
                    const float change=yaw-rootYaw,c=std::cos(change),s=std::sin(change);
                    for(int row=0;row<=6;row+=6){const float x=basis[row],z=basis[row+2];basis[row]=c*x+s*z;basis[row+2]=-s*x+c*z;}
                }
                for(unsigned a=0;a<3;++a)position[a]+=point[a]-rootPosition[a];
                std::memcpy(rootPosition,point,sizeof(point));rootYaw=yaw;
            }
        }
        std::memcpy(output,basis,sizeof(basis));std::memcpy(output+9,position,sizeof(position));
        std::memcpy(tracking,origin,sizeof(origin));drop=eyeDrop;return true;
    }
};
