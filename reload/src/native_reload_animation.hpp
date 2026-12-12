#pragma once
#include "../../src/game_address.hpp"
#include "weapon_parts.hpp"
#include "reload_grip.hpp"
#include <algorithm>
#include <windows.h>
namespace NativeReloadAnimation {
struct Local {float quat[4],position[3];};
struct TubeFeed {
    WeaponParts::Bone samples[9]{};
    unsigned count=0;
};
struct Curve {
    unsigned frames=0,open[2]{},closed=0,closedPart[2]{};float delta[2][256][3]{};bool valid[2]{};
    WeaponParts::Bone pose[2][256]{},closedPose[2]{};bool transforms[2]{};
    ReloadGrip::Vec3 magazineFeed{};
    TubeFeed tube{};
    std::uintptr_t header=0;
};
inline void Sample(const Curve& curve,unsigned part,float fraction,float out[3]){
    for(unsigned a=0;a<3;++a)out[a]=0;
    if(part>1||!curve.valid[part]||!std::isfinite(fraction))return;
    const unsigned closed=curve.closedPart[part]?curve.closedPart[part]:curve.closed;
    const float frame=closed+(float(curve.open[part])-closed)*std::clamp(fraction,0.f,1.f);
    const unsigned lo=unsigned(frame),hi=std::min(lo+1,curve.frames-1);const float t=frame-lo;
    for(unsigned a=0;a<3;++a)out[a]=curve.delta[part][lo][a]*(1-t)+curve.delta[part][hi][a]*t;
}
inline TubeFeed FindTubeFeed(const WeaponParts::Bone* samples,unsigned count,const WeaponParts::Bone& seated){
    using namespace ReloadGrip;
    const Vec3 forward{seated.basis[0],seated.basis[1],seated.basis[2]};
    const Vec3 up{seated.basis[3],seated.basis[4],seated.basis[5]};
    const Vec3 right{seated.basis[6],seated.basis[7],seated.basis[8]};
    for(unsigned end=1;end<count;++end){
        const auto& last=samples[end];
        const Vec3 offset{last.position[0]-seated.position[0],last.position[1]-seated.position[1],last.position[2]-seated.position[2]};
        if(Dot(offset,offset)>1||Dot(forward,{last.basis[0],last.basis[1],last.basis[2]})<.95f)continue;
        // Use only the short forward/rising stroke into the receiver. Other
        // keys carry the shell around the character or reset its hidden mesh.
        for(unsigned start=end>8?end-8:0;start<end;++start){
            const auto& first=samples[start];
            const Vec3 travel{last.position[0]-first.position[0],last.position[1]-first.position[1],last.position[2]-first.position[2]};
            const float depth=Dot(travel,forward),rise=Dot(travel,up);
            if(depth<3||depth>14||rise<1.2f||rise>7||std::fabs(Dot(travel,right))>4||
               Dot(forward,{first.basis[0],first.basis[1],first.basis[2]})<.7f)continue;
            TubeFeed out{};out.count=end-start+1;
            std::copy(samples+start,samples+end+1,out.samples);
            return out;
        }
    }
    return {};
}
inline void QuaternionBasis(const float q[4],float b[9]){
    const float xx=2*q[0]*q[0],yy=2*q[1]*q[1],zz=2*q[2]*q[2],xy=2*q[0]*q[1],xz=2*q[0]*q[2],yz=2*q[1]*q[2],xw=2*q[0]*q[3],yw=2*q[1]*q[3],zw=2*q[2]*q[3];
    b[6]=1-yy-zz;b[7]=xy+zw;b[8]=xz-yw;b[3]=xy-zw;b[4]=1-xx-zz;b[5]=yz+xw;b[0]=xz+yw;b[1]=yz-xw;b[2]=1-xx-yy;
}
inline bool SampleTransform(const Curve& curve,unsigned part,float fraction,WeaponParts::Bone& out){
    if(part>1||!curve.transforms[part]||!std::isfinite(fraction))return false;
    const unsigned close=curve.closedPart[part]?curve.closedPart[part]:curve.closed;
    const float frame=close+(float(curve.open[part])-close)*std::clamp(fraction,0.f,1.f);
    const unsigned lo=unsigned(frame),hi=std::min(lo+1,curve.frames-1);const float t=frame-lo;
    ReloadGrip::BlendBasis(curve.pose[part][lo].basis,curve.pose[part][hi].basis,t,out.basis);
    for(unsigned a=0;a<3;++a)out.position[a]=curve.pose[part][lo].position[a]*(1-t)+curve.pose[part][hi].position[a]*t;
    return WeaponParts::Finite(out);
}
// Express one pose in a new reference frame. Glacier axes are F/U/R.
inline WeaponParts::Bone Rebase(const WeaponParts::Bone& value,const WeaponParts::Bone& from,const WeaponParts::Bone& to){
    WeaponParts::Bone result{};
    auto rotate=[&](const float in[3],float out[3]){float local[3]{};
        for(unsigned q=0;q<3;++q)for(unsigned a=0;a<3;++a)local[q]+=in[a]*from.basis[(2-q)*3+a];
        WeaponParts::Vector(local,to.basis,out);};
    for(unsigned r=0;r<3;++r)rotate(value.basis+r*3,result.basis+r*3);
    float offset[3]{};for(unsigned a=0;a<3;++a)offset[a]=value.position[a]-from.position[a];rotate(offset,result.position);
    for(unsigned a=0;a<3;++a)result.position[a]+=to.position[a];return result;
}
inline bool DeltaPose(const WeaponParts::Bone& value,const WeaponParts::Bone& closed,const WeaponParts::Bone& open,WeaponParts::Bone& result){
    if(!WeaponParts::Finite(value)||!WeaponParts::Finite(closed)||!WeaponParts::Finite(open))return false;
    result=Rebase(value,closed,open);return WeaponParts::Finite(result);
}
// The authored clip may slide forwards (MP7), or rotate (a cylinder). Never
// replace its sign or rotation with a guessed universal backward stroke.
inline bool PullAxis(const Curve& curve,unsigned part,float out[3]){
    if(part>1||!curve.valid[part])return false;Sample(curve,part,1,out);
    const float length=std::sqrt(out[0]*out[0]+out[1]*out[1]+out[2]*out[2]);
    if(length<.15f)return false;for(unsigned a=0;a<3;++a)out[a]/=length;return true;
}
// Manual charging is one linear receiver-axis motion. A Reload clip can
// include lateral handle manipulation in its bone/parent coordinate frame;
// that full clip is not a world-space controller pull. Retain its travel
// amplitude, and express the translation in weapon-root right/up/forward.
inline void LinearBolt(const Curve& curve,unsigned part,float fraction,float fallbackCm,float out[3],const float* forward=nullptr){
    float native[3]{};Sample(curve,part,fraction,native);
    float length=std::sqrt(native[0]*native[0]+native[1]*native[1]+native[2]*native[2]);
    if(part>1||!curve.valid[part])length=std::max(0.f,fallbackCm)*std::clamp(fraction,0.f,1.f);
    for(unsigned a=0;a<3;++a)out[a]=-length*(forward?forward[a]:a==2?1.f:0.f);
}
inline ReloadGrip::Vec3 MagazineFeed(const WeaponParts::Bone* samples,unsigned frames,const WeaponParts::Bone& bind){
    using namespace ReloadGrip;
    Vec3 axis{};
    if(frames<2)return axis;
    const auto& seated=samples[frames-1];
    const Vec3 up{bind.basis[3],bind.basis[4],bind.basis[5]};
    // The animation carries the magazine around the gun before feeding it.
    // Use the final straight stroke with the seated orientation.
    for(unsigned i=frames-1;i>0;--i){
        const auto& clip=samples[i-1];
        const Vec3 delta{seated.position[0]-clip.position[0],seated.position[1]-clip.position[1],seated.position[2]-clip.position[2]};
        const float distance=std::sqrt(Dot(delta,delta));
        if(distance<.6f)continue;
        float rotation=0;
        for(unsigned a=0;a<9;++a){const float q=seated.basis[a]-clip.basis[a];rotation+=q*q;}
        const auto direction=Unit(delta);
        if(distance>8.f||rotation>.01f||Dot(direction,up)<.82f||
           (Dot(axis,axis)>.5f&&Dot(axis,direction)<.995f))break;
        axis=direction;
    }
    return axis;
}
// Native DePackQuats is a pure decoder into our scratch buffer. The game's
// animation slots, actor actions, metadata keys and ammunition are untouched.
template<class Read,class Decode>bool Build(std::uintptr_t exe,std::uintptr_t weapon,const WeaponParts::Model& part,Read read,Decode decode,Curve& output){
    std::uintptr_t header=0,manager=0,data=0,local=0,lookup=0;std::int16_t frames=0;unsigned mask=0,offset=0,size=0;
    if(!read(weapon+0xFC,header)||!header||!read(header+4,frames)||frames<2||frames>256||
       !read(header+8,mask)||!(mask&0x12)||!read(header+0x14,offset)||
       !read(GameAddress::At(exe,0x5AC998),manager)||!manager||!read(manager+0x10,data)||!data||
       !read(manager+0x14,size)||offset>=size||!read(part.model+4,local)||!local||
       (!((mask&16)!=0)&&(!read(part.model+0x20,lookup)||!lookup))||part.count>31)return false;
    const bool raw=(mask&16)!=0;unsigned rawCount=0,rawState=0;std::uint8_t rawIndices[64]{};
    if(raw){
        if(!read(header+0x10,rawState)||rawState>size||size-rawState<4||!read(data+rawState,rawCount)||!rawCount||rawCount>64||
           size-rawState<4+rawCount*4||std::uint64_t(offset)+std::uint64_t(rawCount)*unsigned(frames)*sizeof(Local)>size||!read(part.model+0xC,lookup)||!lookup)return false;
        for(unsigned i=0;i<rawCount;++i){unsigned id=0;std::uint8_t target=0xff;
            if(!read(data+rawState+4+i*4,id)||id>=256||!read(lookup+id,target)||(target!=0xff&&target>=part.count))return false;
            rawIndices[i]=id?target:0xff;}
    }else{
        std::uint8_t channels=0;if(!read(data+offset,channels)||!channels||channels>64||offset+1+channels*3>size)return false;
        for(unsigned i=0;i<channels;++i){std::uint16_t id=0;std::int16_t target=0;
            if(!read(data+offset+1+i*2,id)||id>=512||!read(lookup+id*2,target)||target< -1||
               (target>=0&&unsigned(target)+12>part.count*12))return false;}
    }
    Local rest[31]{};WeaponParts::Bone parent[2]{};WeaponParts::Definition d[2]{},all[31]{};
    bool parentsValid=true;for(unsigned i=0;i<part.count;++i)if(!read(part.definitions+i*64,all[i]))return false;
    const unsigned indices[]{part.slide,part.longSlide};
    unsigned stockClip=part.clip;
    if(stockClip)for(unsigned i=1;i<part.count;++i)if(!std::strcmp(all[i].name,"w_bone_clip")){stockClip=i;break;}
    WeaponParts::Bone restFrame{},clipSamples[256]{},shellSamples[256]{},shellBind{};
    const bool frameValid=part.frame<part.count&&read(part.rest+part.frame*48,restFrame)&&WeaponParts::Finite(restFrame);
    bool clipValid=stockClip&&stockClip<part.count&&frameValid;
    bool shellValid=part.loading&&part.loading<part.count&&frameValid&&
        !std::strcmp(all[part.loading].name,"w_bone_shell")&&
        read(part.rest+part.loading*48,shellBind)&&WeaponParts::Finite(shellBind);
    const auto centerShell=[&](WeaponParts::Bone& bone){
        float offset[3]{};
        WeaponParts::Vector(all[part.loading].center,bone.basis,offset);
        for(unsigned a=0;a<3;++a)bone.position[a]+=offset[a];
    };
    if(shellValid)centerShell(shellBind);
    for(unsigned i=0;i<part.count;++i)if(!read(local+i*sizeof(Local),rest[i]))return false;
    for(unsigned p=0;p<2;++p)if(indices[p]){
        if(!read(part.definitions+indices[p]*64,d[p])||d[p].parent>=part.count||!read(part.rest+d[p].parent*48,parent[p])||!WeaponParts::Finite(parent[p]))return false;}
    Curve curve{};curve.frames=unsigned(frames);curve.closed=curve.frames-1;curve.header=header;
    float first[2][3]{},maximum[2]{};
    for(unsigned f=0;f<curve.frames;++f){WeaponParts::Bone scratch[31]{};
        for(unsigned i=0;i<part.count;++i){std::memcpy(scratch[i].basis,rest[i].quat,16);std::memcpy(scratch[i].position,rest[i].position,12);}
        if(raw){for(unsigned i=0;i<rawCount;++i)if(rawIndices[i]!=0xff){Local value{};
            if(!read(data+offset+(i*curve.frames+f)*sizeof(Local),value))return false;
            std::memcpy(scratch[rawIndices[i]].basis,value.quat,16);std::memcpy(scratch[rawIndices[i]].position,value.position,12);}}
        else decode(header,lookup,scratch,float(f),manager);
        WeaponParts::Bone cumulative[31]{};bool complete[31]{};
        auto cumulativeAt=[&](auto&& self,unsigned i,unsigned depth)->bool{
            if(i>=part.count||depth>part.count)return false;if(complete[i])return true;
            float norm=0;for(unsigned a=0;a<4;++a)norm+=scratch[i].basis[a]*scratch[i].basis[a];
            if(!std::isfinite(norm)||std::fabs(norm-1)>.05f)return false;
            WeaponParts::Bone localPose{};QuaternionBasis(scratch[i].basis,localPose.basis);std::memcpy(localPose.position,scratch[i].position,12);
            const auto parentIndex=all[i].parent;
            if(parentIndex==0xffffffffu||i==0)cumulative[i]=localPose;
            else {if(!self(self,parentIndex,depth+1))return false;const auto& par=cumulative[parentIndex];
                for(unsigned row=0;row<3;++row)WeaponParts::Vector(localPose.basis+row*3,par.basis,cumulative[i].basis+row*3);
                WeaponParts::Vector(localPose.position,par.basis,cumulative[i].position);for(unsigned a=0;a<3;++a)cumulative[i].position[a]+=par.position[a];}
            complete[i]=WeaponParts::Finite(cumulative[i]);return complete[i];
        };
        for(unsigned p=0;p<2;++p)if(indices[p]){
            // Actor Reload also rotates/moves the entire receiver. VR owns
            // that receiver; preserve only mechanism motion relative to it.
            if(frameValid&&cumulativeAt(cumulativeAt,indices[p],0)&&cumulativeAt(cumulativeAt,part.frame,0))
                curve.pose[p][f]=Rebase(cumulative[indices[p]],cumulative[part.frame],restFrame);
            else parentsValid=false;
        }
        if(clipValid){
            clipValid=cumulativeAt(cumulativeAt,stockClip,0)&&cumulativeAt(cumulativeAt,part.frame,0);
            if(clipValid)clipSamples[f]=Rebase(cumulative[stockClip],cumulative[part.frame],restFrame);
        }
        if(shellValid){
            shellValid=cumulativeAt(cumulativeAt,part.loading,0)&&cumulativeAt(cumulativeAt,part.frame,0);
            if(shellValid){shellSamples[f]=Rebase(cumulative[part.loading],cumulative[part.frame],restFrame);centerShell(shellSamples[f]);}
        }
        for(unsigned p=0;p<2;++p)if(indices[p]){
            float delta[3]{};for(unsigned a=0;a<3;++a){const float v=scratch[indices[p]].position[a];
                if(!std::isfinite(v)||std::fabs(v)>10000)return false;if(!f)first[p][a]=v;delta[a]=v-first[p][a];}
            WeaponParts::Vector(delta,parent[p].basis,curve.delta[p][f]);
        }
    }
    // Custom_Pistol#Reload starts with the bolt held BACK. The final frame is
    // closed. Select the last fully open frame, then traverse the release
    // segment backwards for a controller pull; do not spend most hand travel
    // traversing the long constant-pose portion at the beginning of Reload.
    for(unsigned p=0;p<2;++p){float closed[3]{};
        if(parentsValid&&part.cylinder&&indices[p])for(unsigned f=0;f<curve.frames;++f)for(unsigned a=0;a<3;++a)
            curve.delta[p][f][a]=curve.pose[p][f].position[a];
        std::memcpy(closed,curve.delta[p][curve.closed],12);
        for(unsigned f=0;f<curve.frames;++f){float squared=0;
            for(unsigned a=0;a<3;++a){curve.delta[p][f][a]-=closed[a];squared+=curve.delta[p][f][a]*curve.delta[p][f][a];}
            float rotation=0;if(parentsValid&&indices[p])for(unsigned a=0;a<9;++a){const float v=curve.pose[p][f].basis[a]-curve.pose[p][curve.closed].basis[a];rotation+=v*v;}
            const float distance=std::sqrt(squared+rotation*4.f);
            if(distance>=maximum[p]-.0001f){maximum[p]=std::max(maximum[p],distance);curve.open[p]=f;}
        }
        curve.valid[p]=maximum[p]>.15f&&maximum[p]<20;curve.closedPart[p]=curve.closed;
        curve.transforms[p]=curve.valid[p]&&parentsValid;curve.closedPose[p]=curve.pose[p][curve.closed];
        if(curve.valid[p])for(unsigned f=curve.open[p]+1;f<curve.frames;++f){float length=0;
            for(float v:curve.delta[p][f])length+=v*v;
            float rotation=0;if(curve.transforms[p])for(unsigned a=0;a<9;++a){const float v=curve.pose[p][f].basis[a]-curve.closedPose[p].basis[a];rotation+=v*v;}
            if(length<.0004f&&rotation<.0004f){curve.closedPart[p]=f;break;}}

    }
    if(clipValid)curve.magazineFeed=MagazineFeed(clipSamples,curve.frames,part.clipRest);
    if(shellValid)curve.tube=FindTubeFeed(shellSamples,curve.frames,shellBind);
    if(!curve.valid[0]&&!curve.valid[1]&&!curve.tube.count&&ReloadGrip::Dot(curve.magazineFeed,curve.magazineFeed)<.5f)return false;
    output=curve;return true;
}
using Decode=void(__thiscall*)(void*,const void*,void*,float,void*);
template<class Read>bool BuildNative(std::uintptr_t exe,std::uintptr_t weapon,const WeaponParts::Model& part,Read read,Curve& out){
    return Build(exe,weapon,part,read,[&](auto header,auto lookup,auto* scratch,float frame,auto manager){
        reinterpret_cast<Decode>(GameAddress::At(exe,0x1899C0))(reinterpret_cast<void*>(header),reinterpret_cast<void*>(lookup),scratch,frame,reinterpret_cast<void*>(manager));},out);
}
}
