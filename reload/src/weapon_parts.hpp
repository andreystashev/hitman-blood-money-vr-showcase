#pragma once
#include "../../src/game_address.hpp"
#include <cstdint>
#include <cstring>
#include <cmath>
#include <initializer_list>
namespace WeaponParts {
struct Bone {float basis[9]{},position[3]{};};
struct Definition {float center[3];std::uint32_t parent;float size[3];char name[34];std::uint8_t id,body;};
static_assert(sizeof(Bone)==48&&sizeof(Definition)==64);
struct Model {
    std::uintptr_t ground=0,model=0,definitions=0,rest=0,primitive=0;
    unsigned count=0,frame=0,clip=0,clipMask=0,slide=0,longSlide=0,cylinder=0,loading=0,ejection=0;
    Definition magazine{};Bone clipRest{};
    float center[3]{},size[3]{},feedOffset[3]{},feed[3]{};
    bool pairedMagazine=false;float alternateFeedOffset[3]{};
};
inline bool ClipName(const char* name){return !std::strncmp(name,"w_bone_clip",11)&&(name[11]==0||name[11]=='_'||(name[11]>='0'&&name[11]<='9'));}
inline bool PairedClipName(const char* name){return !std::strcmp(name,"w_bone_clip_double")||!std::strcmp(name,"w_bone_clip_dobble");}
inline bool SlideName(const char* name){return !std::strncmp(name,"w_bone_slide",12)&&(name[12]==0||name[12]=='_');}
inline bool Finite(const Bone& b){for(float v:b.basis)if(!std::isfinite(v)||std::fabs(v)>1.01f)return false;
    for(float v:b.position)if(!std::isfinite(v)||std::fabs(v)>10000)return false;return true;}
inline void Vector(const float* local,const float* basis,float* out){for(unsigned a=0;a<3;++a)
    out[a]=local[0]*basis[6+a]+local[1]*basis[3+a]+local[2]*basis[a];}
template<class Read>bool Inspect(std::uintptr_t exe,std::uintptr_t ground,unsigned clip,Read read,Model& out,bool requireClip=true){
    Model p{};p.ground=ground;p.clip=clip;
    auto data=[&](std::uint32_t handle,std::uintptr_t& value){
        if(handle&0x80000000u)value=handle&0x7fffffffu;
        else if(!handle||handle>0x100000||!read(GameAddress::At(exe,0x4C3E08)+handle*4,value))return false;
        return value>=0x10000;};
    std::uintptr_t base=0,primitive=0,property=0,bones=0;std::uint32_t h=0,defs=0,rest=0;std::uint16_t type=0;
    if(!ground||!read(ground+4,base)||!base||!read(base+0x68,h)||!data(h,primitive)||
       !read(primitive+2,type)||!read(ground+0x6C,p.model)||!p.model||
       !read(p.model+0x1FC,p.count)||(requireClip&&!clip))return false;
    if(type==7){std::uint8_t flags=0;
        if(!read(primitive+0xC,flags)||!(flags&1)||!read(primitive+0x10,h)||!data(h,property)||
           !read(property+4,h)||!data(h,bones)||!read(bones+4,defs)||!read(bones+8,rest))return false;
        if((p.count<2||p.count>31)&&!read(bones,p.count))return false;
    }else if(type==1){if(!read(primitive+0x90,defs)||!read(primitive+0x88,rest))return false;}
    else return false;
    if(!data(defs,p.definitions)||!data(rest,p.rest))return false;
    if(p.count<2||p.count>31||clip>=p.count)return false;
    p.primitive=primitive;unsigned bolt=0;
    for(unsigned i=1;i<p.count;++i){Definition d{};if(!read(p.definitions+i*64,d)||!std::memchr(d.name,0,sizeof(d.name)))return false;
        if(!std::strcmp(d.name,"w_bone_frame"))p.frame=i;
        // Desert_Eagle's shipped skeleton spells this bone "silde".
        if(SlideName(d.name)||!std::strcmp(d.name,"w_bone_silde")){if(!p.slide)p.slide=i;else if(!p.longSlide)p.longSlide=i;}
        if(!std::strcmp(d.name,"w_bone_longslide"))p.longSlide=i;
        if(!std::strcmp(d.name,"w_bone_bolt")||!std::strcmp(d.name,"w_bone_breech")||!std::strcmp(d.name,"w_bone_bolt_carrier")||!std::strcmp(d.name,"w_bone_boltaction_01"))bolt=i;
        if(!std::strcmp(d.name,"w_bone_cylinder"))p.cylinder=i;
        if(!std::strcmp(d.name,"w_bone_shellhatch"))p.ejection=i;
        if(!std::strcmp(d.name,"w_bone_break")||!std::strcmp(d.name,"w_bone_shell"))p.loading=i;
        if(!std::strcmp(d.name,"w_bone_pump")||!std::strcmp(d.name,"w_bone_forearm")||!std::strcmp(d.name,"w_bone_bolt_handle"))bolt=i;
        if(i==clip)p.magazine=d;
    }
    if(!p.slide)p.slide=bolt;else if(!p.longSlide&&bolt!=p.slide)p.longSlide=bolt;
    if(!requireClip){if(!p.frame)return false;out=p;return true;}
    p.clipMask=1u<<clip;
    if(!p.frame||!ClipName(p.magazine.name)||
       !read(p.rest+clip*48,p.clipRest)||!Finite(p.clipRest))return false;
    float centerOffset[3]{},feedLocal[3]{};Vector(p.magazine.center,p.clipRest.basis,centerOffset);
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(p.magazine.center[a])||!std::isfinite(p.magazine.size[a])||p.magazine.size[a]<=0||p.magazine.size[a]>30)return false;
        p.center[a]=p.clipRest.position[a]+centerOffset[a];
        p.size[a]=std::fabs(p.clipRest.basis[6+a])*p.magazine.size[0]+
            std::fabs(p.clipRest.basis[3+a])*p.magazine.size[1]+std::fabs(p.clipRest.basis[a])*p.magazine.size[2];
        feedLocal[a]=p.magazine.center[a];
    }
    feedLocal[1]+=p.magazine.size[1];Vector(feedLocal,p.clipRest.basis,p.feed);
    for(unsigned a=0;a<3;++a){p.feed[a]+=p.clipRest.position[a];p.feedOffset[a]=p.feed[a]-p.center[a];}
    out=p;return true;
}
template<class Read>bool InspectMechanism(std::uintptr_t exe,std::uintptr_t ground,Read read,Model& out){
    return Inspect(exe,ground,0,read,out,false);
}
template<class Read>bool InspectWeapon(std::uintptr_t exe,std::uintptr_t weapon,std::uintptr_t ground,Read read,Model& out){
    unsigned clip=0;Model part{};
    if(!read(weapon+0x10C,clip))return false;
    const bool legacyClipMissing=clip==0;
    if(!clip){
        // W2000 keeps a zero legacy clip index; upgraded meshes are selected
        // by visible IDs instead. Discover those before requiring a clip.
        Model skeleton{};if(!InspectMechanism(exe,ground,read,skeleton))return false;
        std::uintptr_t table=0,operation=0;unsigned visibleCount=0;
        const bool custom=read(weapon,table)&&table&&read(table+0x2D0,operation)&&operation==GameAddress::At(exe,0x24A850);
        if(custom&&(!read(weapon+0x15C,visibleCount)||visibleCount>20))return false;
        for(unsigned i=1;i<skeleton.count&&!clip;++i){Definition d{};if(!read(skeleton.definitions+i*64,d)||!ClipName(d.name))continue;
            if(!custom)clip=i;
            else for(unsigned n=0;n<visibleCount;++n){std::uint32_t id=0;if(!read(weapon+0x160+n*4,id))return false;if(id==d.id){clip=i;break;}}
        }
    }
    if(!Inspect(exe,ground,clip,read,part))return false;
    // Custom weapons retain their legacy clip index after upgrades. Read
    // their authored visible IDs, including a multi-part/twin magazine.
    // This list stays stable while physical reload hides the original meshes.
    std::uintptr_t table=0,operation=0;unsigned count=0;
    if(read(weapon,table)&&table&&read(table+0x2D0,operation)&&operation==GameAddress::At(exe,0x24A850)){
        if(!read(weapon+0x15C,count)||count>20)return false;
        unsigned selected=0,mask=0;bool selectedPaired=false;
        for(unsigned i=1;i<part.count;++i){Definition d{};if(!read(part.definitions+i*64,d))return false;
            if(!ClipName(d.name))continue;
            for(unsigned n=0;n<count;++n){std::uint32_t id=0;if(!read(weapon+0x160+n*4,id))return false;
                if(id==d.id){mask|=1u<<i;const bool paired=PairedClipName(d.name);
                    if(!selected||paired||(i==clip&&!selectedPaired)){selected=i;selectedPaired=paired;}}}
        }
        if(selected){
            if(selected!=clip&&!Inspect(exe,ground,selected,read,part))return false;
            part.clipMask=mask;
            if(mask&(mask-1)){
                float low[3]{},high[3]{};for(unsigned a=0;a<3;++a){low[a]=part.center[a]-part.size[a];high[a]=part.center[a]+part.size[a];}
                for(unsigned i=1;i<part.count;++i)if((mask&(1u<<i))&&i!=part.clip){Model extra{};if(!Inspect(exe,ground,i,read,extra))return false;
                    for(unsigned a=0;a<3;++a){low[a]=std::fmin(low[a],extra.center[a]-extra.size[a]);high[a]=std::fmax(high[a],extra.center[a]+extra.size[a]);}}
                for(unsigned a=0;a<3;++a){part.center[a]=(low[a]+high[a])*.5f;part.size[a]=(high[a]-low[a])*.5f;part.feedOffset[a]=part.feed[a]-part.center[a];}
            }
        }
        // Custom assemblies contain the stock and replacement bolt/slide
        // in one skeleton. Grip and animate the part from the active kit.
        Definition alternate{};
        if(part.longSlide&&!read(part.definitions+part.longSlide*64,alternate))return false;
        if(legacyClipMissing||!std::strcmp(alternate.name,"w_bone_longslide")){
            unsigned activeSlide=0,activeSecond=0;
            for(unsigned i=1;i<part.count;++i){Definition d{};if(!read(part.definitions+i*64,d))return false;
                if(!SlideName(d.name)&&std::strcmp(d.name,"w_bone_longslide")&&std::strcmp(d.name,"w_bone_boltaction_01"))continue;
                bool visible=false;for(unsigned n=0;n<count;++n){std::uint32_t id=0;if(!read(weapon+0x160+n*4,id))return false;visible=visible||id==d.id;}
                if(visible){if(!activeSlide)activeSlide=i;else if(!activeSecond)activeSecond=i;}
            }
            if(activeSlide||legacyClipMissing){part.slide=activeSlide;part.longSlide=activeSecond;}
        }
    }
    // Only the authored taped-clip variants have two independent feeds.
    // Their normal clip fixes the actual receiver mouth; the assembly's
    // centre lies between its two side-by-side native magazines. Do not use
    // the wide assembly's bounding-box centre as a fictional feed mouth.
    if(PairedClipName(part.magazine.name)){
        for(unsigned i=1;i<part.count;++i){Definition d{};if(!read(part.definitions+i*64,d))return false;
            if(std::strcmp(d.name,"w_bone_clip"))continue;
            Model single{};if(!Inspect(exe,ground,i,read,single))return false;
            float separation=0;for(unsigned a=0;a<3;++a){const float v=2*(part.center[a]-single.center[a]);separation+=v*v;}
            if(separation<.25f||separation>100.f)break;
            part.pairedMagazine=true;
            for(unsigned a=0;a<3;++a){part.feed[a]=single.feed[a];part.feedOffset[a]=single.feed[a]-part.center[a];
                part.alternateFeedOffset[a]=single.feed[a]+part.center[a]-2*single.center[a];}
            break;
        }
    }
    out=part;return true;
}
// Only the native slide meshes move; frame, barrel, magazines and optics retain
// their authored poses. The input is a fresh cumulative buffer every call.
inline bool Pull(Bone* bones,unsigned count,unsigned frame,unsigned slide,unsigned longSlide,float distance){
    if(!bones||frame>=count||!frame||!slide||slide>=count||longSlide>=count||!std::isfinite(distance)||distance<0||distance>15||!Finite(bones[frame]))return false;
    for(unsigned i:{slide,longSlide})if(i&&i<count){if(!Finite(bones[i]))return false;}
    for(unsigned i:{slide,longSlide})if(i&&i<count)for(unsigned a=0;a<3;++a)bones[i].position[a]-=bones[frame].basis[a]*distance;
    return true;
}
}
