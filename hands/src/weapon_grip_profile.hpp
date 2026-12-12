#pragma once
#include "hands_weapon_grip.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <locale>
#include <iomanip>

// Persistent weapon coordinates: X right, Y up, Z muzzle, metres/degrees.
// No player addresses, transient REFs or hand-dependent socket coordinates.
namespace WeaponGrip {
struct Pose {float offset[3]{},angles[3]{},curl=.65f,elbow=0;};
struct Socket {float position[3]{},radius=.12f;Pose hands[2]{};};
struct Frame {float origin[3]{},basis[9]{0,0,1,0,1,0,1,0,0};};
struct Profile {std::uint32_t enabled=0;Socket sockets[2]{};std::uint32_t modelValid=0;Frame model{};Profile(){sockets[1].position[2]=.30f;}};
inline bool Valid(const Profile& p){
    if(p.enabled>1||p.modelValid>1||!HandsMath::Detail::Finite(p.model.origin,3))return false;
    if(p.modelValid&&(!HandsMath::Detail::Finite(p.model.origin,3)||!HandsMath::Detail::Orthonormal(p.model.basis,false)))return false;
    for(float v:p.model.origin)if(std::fabs(v)>3)return false;
    for(const auto& s:p.sockets){
        if(!HandsMath::Detail::Finite(s.position,3)||!std::isfinite(s.radius)||s.radius<.025f||s.radius>.25f)return false;
        for(float v:s.position)if(std::fabs(v)>1.f)return false;
        for(const auto& h:s.hands){
            if(!HandsMath::Detail::Finite(h.offset,3)||!HandsMath::Detail::Finite(h.angles,3)||!std::isfinite(h.curl)||h.curl<0||h.curl>1||!std::isfinite(h.elbow)||std::fabs(h.elbow)>120)return false;
            for(float v:h.offset)if(std::fabs(v)>.25f)return false;
            for(float v:h.angles)if(std::fabs(v)>180)return false;
        }
    }
    float d=0;for(int a=0;a<3;++a){float x=p.sockets[1].position[a]-p.sockets[0].position[a];d+=x*x;}
    return d>=.0064f&&d<=1.44f;
}
inline void Vector(const Frame& f,const float local[3],float out[3]){
    for(int a=0;a<3;++a)out[a]=local[0]*f.basis[6+a]+local[1]*f.basis[3+a]+local[2]*f.basis[a];
}
inline void Point(const Frame& f,const float local[3],float units,float out[3]){
    Vector(f,local,out);for(int a=0;a<3;++a)out[a]=f.origin[a]+out[a]*units;
}
inline bool ModelFrame(const Profile& profile,const Frame& model,float units,Frame& weapon){
    if(!Valid(profile)||!profile.modelValid||!HandsMath::Detail::Orthonormal(model.basis,false))return false;
    Point(model,profile.model.origin,units,weapon.origin);
    for(int row=0;row<3;++row)Vector(model,profile.model.basis+3*row,weapon.basis+3*row);
    return HandsMath::Detail::Orthonormal(weapon.basis,false);
}
inline void Local(const Frame& f,const float world[3],float out[3]){
    const int rows[3]{6,3,0};for(int c=0;c<3;++c){out[c]=0;for(int a=0;a<3;++a)out[c]+=world[a]*f.basis[rows[c]+a];}
}
inline bool Basis(const float forward[3],const float up[3],Frame& out){
    if(!HandsMath::Detail::Finite(forward,3)||!HandsMath::Detail::Finite(up,3))return false;
    float n=0;for(int a=0;a<3;++a)n+=forward[a]*forward[a];if(n<.0001f)return false;
    float dot=0;for(int a=0;a<3;++a){out.basis[a]=forward[a]/std::sqrt(n);dot+=up[a]*out.basis[a];}
    n=0;for(int a=0;a<3;++a){out.basis[3+a]=up[a]-dot*out.basis[a];n+=out.basis[3+a]*out.basis[3+a];}if(n<.0001f)return false;
    for(int a=0;a<3;++a)out.basis[3+a]/=std::sqrt(n);
    out.basis[6]=out.basis[4]*out.basis[2]-out.basis[5]*out.basis[1];
    out.basis[7]=out.basis[5]*out.basis[0]-out.basis[3]*out.basis[2];
    out.basis[8]=out.basis[3]*out.basis[1]-out.basis[4]*out.basis[0];
    return HandsMath::Detail::Orthonormal(out.basis,false);
}
// Native wrist whose existing attachment produces this weapon frame.
inline bool NativeWrist(const float gripAxes[9],const Frame& weapon,HandsMath::Transform& wrist){
    const float identity[9]{0,0,1,0,1,0,1,0,0};float f[3]{},u[3]{};Frame from{};
    if(!HandsWeaponGrip::WorldAxes(gripAxes,identity,f,u)||!Basis(f,u,from))return false;
    for(int row=0;row<3;++row){float local[3]{};Local(from,identity+row*3,local);Vector(weapon,local,wrist.rotation+row*3);}
    std::memcpy(wrist.position,weapon.origin,sizeof(wrist.position));return HandsMath::Detail::ValidTransform(wrist,false);
}
inline void Rotate(float v[3],const float degrees[3]){
    constexpr float rad=.017453292519943295f;
    for(int axis=0;axis<3;++axis){const int b=(axis+1)%3,c=(axis+2)%3;const float s=std::sin(degrees[axis]*rad),co=std::cos(degrees[axis]*rad),x=v[b],y=v[c];v[b]=co*x-s*y;v[c]=s*x+co*y;}
}
inline bool HasWristRotation(const Pose& pose){
    return pose.angles[0]!=0||pose.angles[1]!=0||pose.angles[2]!=0;
}
inline bool HasWristOffset(const Pose& pose){
    return pose.offset[0]!=0||pose.offset[1]!=0||pose.offset[2]!=0;
}
inline bool HasWristPose(const Pose& pose){
    return HasWristRotation(pose)||HasWristOffset(pose);
}
inline int WristRotationSource(const Socket& socket,int hand){
    return !HasWristRotation(socket.hands[hand])&&HasWristRotation(socket.hands[1-hand])?1-hand:hand;
}
// A lone authored wrist is mirrored across the gun's centreline.
// Preserve the common socket and explicit per-hand settings in the profile.
inline void WristPoint(const Profile& p,int socket,int hand,float point[3]){
    const auto& grip=p.sockets[socket];
    const bool mirror=!HasWristPose(grip.hands[hand])&&HasWristPose(grip.hands[1-hand]);
    const auto& pose=grip.hands[mirror?1-hand:hand];
    for(int a=0;a<3;++a)point[a]=grip.position[a]+pose.offset[a];
    if(mirror)point[0]=-point[0];
}
// Visual poses use stable physical-hand axes, independent of native ownership.
inline bool Wrist(const Profile& p,int socket,int hand,const Frame& weapon,float units,HandsMath::Transform& out){
    if(!Valid(p)||socket<0||socket>1||hand<0||hand>1||!std::isfinite(units)||units<=0)return false;
    const auto& s=p.sockets[socket];const int source=WristRotationSource(s,hand);
    const auto& pose=s.hands[source];
    float gripAxes[9]{};if(!HandsMath::ControllerGripAxes(source,gripAxes)||!NativeWrist(gripAxes,weapon,out))return false;
    float point[3]{};WristPoint(p,socket,hand,point);Point(weapon,point,units,out.position);
    for(int row=0;row<3;++row){
        float local[3]{};Local(weapon,out.rotation+row*3,local);Rotate(local,pose.angles);
        if(source!=hand){
            local[0]=-local[0];
            if(row==1)for(float& axis:local)axis=-axis; // Opposite thumb axis.
        }
        Vector(weapon,local,out.rotation+row*3);
    }
    return HandsMath::Detail::ValidTransform(out,false);
}
// Compensate the weapon attacher while changing the visual wrist pose.
// Local transform uses Glacier F/U/R rows and ordinary XYZ translation.
inline bool AttachmentDelta(const HandsMath::Transform& visual,const HandsMath::Transform& native,float offset[3],float basis[9]){
    if(!HandsMath::Detail::ValidTransform(visual,false)||!HandsMath::Detail::ValidTransform(native,false))return false;
    const int rows[3]{6,3,0};
    for(int c=0;c<3;++c){offset[c]=0;for(int a=0;a<3;++a)offset[c]+=(native.position[a]-visual.position[a])*visual.rotation[rows[c]+a];}
    for(int row=0;row<3;++row)for(int c=0;c<3;++c){basis[row*3+c]=0;for(int a=0;a<3;++a)basis[row*3+c]+=native.rotation[row*3+a]*visual.rotation[rows[c]+a];}
    return HandsMath::Detail::Orthonormal(basis,false);
}
constexpr unsigned Rows=22;
inline float* Field(Profile& p,unsigned row,int socket,int hand){
    auto& s=p.sockets[socket];auto& h=s.hands[hand];
    if(row>=2&&row<=4)return &s.position[row-2];if(row==5)return &s.radius;
    if(row>=7&&row<=9)return &h.offset[row-7];if(row>=10&&row<=12)return &h.angles[row-10];
    if(row==13)return &h.curl;if(row==14)return &h.elbow;return nullptr;
}
inline bool Edit(Profile& p,unsigned row,int socket,int hand,int direction,bool fine){
    if(row==16){p.enabled=direction==0?!p.enabled:direction>0;return true;}
    float* value=Field(p,row,socket,hand);if(!value||!direction)return false;
    Profile candidate=p;float* v=Field(candidate,row,socket,hand);
    const bool angle=(row>=10&&row<=12)||row==14;
    const float step=row==13?(fine?.01f:.05f):angle?(fine?.5f:2.f):(fine?.001f:.005f);
    const float low=row==5?.025f:row==13?0:angle?(row==14?-120.f:-180.f):(row>=7?-.25f:-1.f);
    const float high=row==5?.25f:row==13?1:angle?(row==14?120.f:180.f):(row>=7?.25f:1.f);
    *v=std::clamp(*v+direction*step,low,high);if(!Valid(candidate))return false;p=candidate;return true;
}
struct ProfileId {
    int type;
    std::uint32_t variant;
    constexpr ProfileId(int type,std::uint32_t variant=0):type(type),variant(variant){}
    bool operator<(const ProfileId& other) const {
        return type<other.type||(type==other.type&&variant<other.variant);
    }
};
using Library=std::map<ProfileId,Profile>;
inline Library::const_iterator Find(const Library& profiles,ProfileId id){
    auto found=profiles.find(id);
    return found==profiles.end()&&id.variant?profiles.find(id.type):found;
}
inline std::string Serialize(const Library& profiles){
    std::ostringstream out;out.imbue(std::locale::classic());out<<"; Blood Money VR weapon grips: metres / degrees, X right Y up Z muzzle\n[GripProfiles]\nVersion=1\n"<<std::setprecision(9);
    for(const auto& entry:profiles){if(!Valid(entry.second))continue;const auto& p=entry.second;out<<"\n[Weapon_"<<entry.first.type;
        if(entry.first.variant)out<<".Variant_"<<entry.first.variant;
        out<<"]\nEnabled="<<p.enabled<<"\nModelValid="<<p.modelValid<<'\n';
        for(int a=0;a<3;++a)out<<"ModelOrigin"<<a<<'='<<p.model.origin[a]<<'\n';
        for(int a=0;a<9;++a)out<<"ModelBasis"<<a<<'='<<p.model.basis[a]<<'\n';
        for(int s=0;s<2;++s){for(int a=0;a<3;++a)out<<"S"<<s<<".Position"<<a<<'='<<p.sockets[s].position[a]<<'\n';out<<"S"<<s<<".Radius="<<p.sockets[s].radius<<'\n';
            for(int h=0;h<2;++h)for(unsigned row=7;row<=14;++row){Profile copy=p;out<<"S"<<s<<".H"<<h<<".F"<<row<<'='<<*Field(copy,row,s,h)<<'\n';}}
    }return out.str();
}
inline bool Parse(const std::string& text,Library& result){
    if(text.size()>1024*1024)return false;Library next;std::istringstream in(text.rfind("\xEF\xBB\xBF",0)==0?text.substr(3):text);in.imbue(std::locale::classic());std::string line;ProfileId id{-1};bool version=false;
    auto number=[](const std::string& s,float& v){std::istringstream n(s);n.imbue(std::locale::classic());if(!(n>>v))return false;n>>std::ws;return n.eof()&&!n.bad()&&std::isfinite(v);};
    auto idNumber=[](const std::string& value,unsigned long long max,unsigned long long& parsed) {
        if(value.empty()||value.find_first_not_of("0123456789")!=value.npos)return false;
        try{parsed=std::stoull(value);}catch(...){return false;}
        return parsed<=max;
    };
    while(std::getline(in,line)){
        if(!line.empty()&&line.back()=='\r')line.pop_back();if(line.empty()||line[0]==';'||line[0]=='#')continue;
        if(line.front()=='['){
            id=ProfileId{-1};
            if(line=="[GripProfiles]")id=ProfileId{-2};
            else if(line.rfind("[Weapon_",0)==0&&line.back()==']'){
                const auto key=line.substr(8,line.size()-9);
                const auto suffix=key.find(".Variant_");
                unsigned long long type=0,variant=0;
                if(!idNumber(key.substr(0,suffix),65535,type)||
                   (suffix!=key.npos&&(!idNumber(key.substr(suffix+9),0xffffffffull,variant)||!variant)))return false;
                id={static_cast<int>(type),static_cast<std::uint32_t>(variant)};
                if(next.size()>=256||!next.emplace(id,Profile{}).second)return false;
            }
            continue;
        }
        const auto eq=line.find('=');if(eq==std::string::npos)return false;const auto key=line.substr(0,eq),value=line.substr(eq+1);float f=0;if(id.type==-2&&key=="Version"){if(value!="1")return false;version=true;continue;}
        if(id.type<0)continue;if(!number(value,f))return false;auto& p=next.at(id);bool known=false;
        if(key=="Enabled"||key=="ModelValid"){if(f!=0&&f!=1)return false;(key=="Enabled"?p.enabled:p.modelValid)=static_cast<unsigned>(f);known=true;}
        for(int a=0;a<3;++a)if(key=="ModelOrigin"+std::to_string(a)){p.model.origin[a]=f;known=true;}
        for(int a=0;a<9;++a)if(key=="ModelBasis"+std::to_string(a)){p.model.basis[a]=f;known=true;}
        for(int s=0;s<2;++s){const auto prefix="S"+std::to_string(s)+".";
            for(int a=0;a<3;++a)if(key==prefix+"Position"+std::to_string(a)){p.sockets[s].position[a]=f;known=true;}
            if(key==prefix+"Radius"){p.sockets[s].radius=f;known=true;}
            for(int h=0;h<2;++h)for(unsigned row=7;row<=14;++row)if(key==prefix+"H"+std::to_string(h)+".F"+std::to_string(row)){*Field(p,row,s,h)=f;known=true;}}
        if(!known)return false;
    }
    if(!version)return false;for(const auto& entry:next)if(!Valid(entry.second))return false;result=next;return true;
}
}
