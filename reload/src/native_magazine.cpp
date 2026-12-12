#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "native_magazine.hpp"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <atomic>
#include "weapon_parts.hpp"
#include "casing_flight.hpp"
#include "../../src/runtime_cost.hpp"
#include "reload_profiles.hpp"
#include "../../interaction/src/throw_motion.hpp"
#include "../../src/elevator_transport.hpp"
#include "../../src/throw_flight_bridge.hpp"
namespace NativeMagazine {namespace {
std::uintptr_t executable=0;
Logger logger=nullptr;
bool weaponParts=false;
std::atomic<bool> physicsBridgeReady{false};
Model collisionModels[128]{};
SRWLOCK collisionLock=SRWLOCK_INIT;
void Trace(const char* step,std::uintptr_t object=0,unsigned phase=0){if(!logger)return;
    char line[160];std::snprintf(line,sizeof(line),"Native magazine: %s object=0x%08lx phase=%u",step,static_cast<unsigned long>(object),phase);logger(line);}
struct Prefix{std::uintptr_t rva;const char* bytes;};
constexpr Prefix prefixes[]{
    {0xFD330,"8b41048b503cc1ea0a"},
    {0x2186E0,"568b74240885f60f84b8000000"},
    {0xE5BE0,"a1c0a08b0085c07501"},{0xE5BC0,"a1c0a08b0085c07501cc51"},
    {0x2493B0,"8a44240484c074098b8164010000c20400"},
    {0xE69A0,"8b4904e998d1f4ff"},{0xE6990,"8b4904e9a8cbf4ff"},
    {0xE5D20,"568bf185f6743a8b4e04e811c9f4ff85c07410"},
    {0x1743F0,"81ec800000005355578bf98b4f246800007a44"},
    {0x174340,"83ec28535556578b7c243c8bd98d4754"},
    {0x24C1D0,"568bf18b06ff900003000083f807"},
    {0xE6670,"8b5424148b0156528b542418528b54241052ff90900100008bf085f675045ec21400"}
    ,{0xE5E50,"8b4904e908f4f4ff"},{0xE5E60,"8b4904e978e8f4ff"}
    ,{0x115DE0,"8b5424088b41048b898400000052"}
    ,{0x31DB0,"8b442404568bf1578b7e6885ff894668"}
    ,{0x1899C0,"51568bf18b4608a8020f84b0000000a900000004"}
    ,{0x24CED0,"81eca8000000568bb424bc0000008b06578bf98bce"}
    ,{0x174900,"83ec1c8a44242484c0558b6c242456578bf9c744240c00000000"}
    ,{0x34640,"8a44240484c0740f6a006800002000e86cf9ffff"}
    ,{0x33FC0,"8b54240483ec1855568bf18b4c242885d157"}
    ,{0x1741A0,"51568bf18a86e8000000"}
};
using Resolve=void*(__cdecl*)(std::uint32_t);
using Reference=std::uint32_t(__thiscall*)(void*);
using Control=std::uintptr_t(__thiscall*)(void*,bool);
using DuplicateInit=void*(__thiscall*)(void*,void*,const float*,const float*,const char*,bool);
using Transform=void(__thiscall*)(void*,float*,float*);
using SetTransform=void(__thiscall*)(void*,const float*,const float*);
using Find=std::uintptr_t(__thiscall*)(void*,const char*);
using Action=void(__thiscall*)(void*);
using Flag=void(__thiscall*)(void*,bool);
using HideBone=void(__thiscall*)(void*,unsigned,bool);
using ClassMask=void(__thiscall*)(void*,unsigned);
using Controls=void(__thiscall*)(void*,unsigned,unsigned);
// The retail EXE leaves EAX unspecified here, despite the reconstructed
// source's bool return. Confirm the written handle instead of reading AL.
using SetPrimitive=void(__thiscall*)(void*,std::uint32_t);
using SpawnShell=void(__thiscall*)(void*,const float*,const float*,const float*,void*,bool);
struct Velocity{float oldMat[9],mat[9],oldPos[3],pos[3];};
static_assert(sizeof(Velocity)==0x60);
using SetVelocity=void(__thiscall*)(void*,const Velocity*);
using Send=void(__thiscall*)(void*,unsigned int,void*,void*);
template<class T>bool Read(std::uintptr_t at,T& out){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&n)&&n==sizeof(out);}
unsigned Nibble(char c){return c<='9'?unsigned(c-'0'):unsigned(c-'a'+10);}
bool Signature(std::uintptr_t at,const char* bytes){unsigned char actual[64]{},expected[64]{};
    const auto length=std::strlen(bytes);if(length%2||length/2>sizeof(actual))return false;
    for(unsigned i=0;i<length/2;++i){if(!Read(at+i,actual[i]))return false;
        expected[i]=static_cast<unsigned char>(Nibble(bytes[i*2])<<4|Nibble(bytes[i*2+1]));}
    return GameSignature::MatchAddress(at,actual,expected,length/2);}
std::uintptr_t ResolveRef(std::uint32_t ref){return executable&&ref?reinterpret_cast<std::uintptr_t>(reinterpret_cast<Resolve>(GameAddress::At(executable,0xE5BE0))(ref)):0;}
std::uintptr_t Scene(){std::uintptr_t sys=0,engine=0,scene=0;return Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0x90,scene)?scene:0;}
std::uintptr_t Method(std::uintptr_t object,unsigned offset){std::uintptr_t table=0,method=0;return Read(object,table)&&table>=GameAddress::At(executable,0x350000)&&table<GameAddress::At(executable,0x430000)&&Read(table+offset,method)&&method>=GameAddress::At(executable,0x1000)&&method<GameAddress::At(executable,0x350000)?method:0;}
bool Geom(std::uintptr_t object){std::uintptr_t base=0;return Method(object,0x9C)&&Read(object+4,base)&&base;}
bool Valid(const ReloadGame::Transform& pose){if(!pose.valid)return false;for(float v:pose.basis)if(!std::isfinite(v))return false;for(float v:pose.position)if(!std::isfinite(v))return false;return true;}
float CenterOffset(const Model& m,const float* basis,unsigned a){
    // Glacier TransformVector stores the local X axis in the last row.
    return m.center[0]*basis[6+a]+m.center[1]*basis[3+a]+m.center[2]*basis[a];
}
bool RootPose(const Model& model,ReloadGame::Transform& output){output={};if(!Current(model))return false;
    reinterpret_cast<Transform>(GameAddress::At(executable,0xE6990))(reinterpret_cast<void*>(model.object),output.basis,output.position);output.valid=true;return Valid(output);}
bool Parts(const ReloadGame::Context& context,WeaponParts::Model& out){
    if(!ReloadProfiles::DetachableMagazine(context.weaponType))return false;
    const auto reader=[](std::uintptr_t at,auto& value){return Read(at,value);};
    return (context.weaponGeometry&&WeaponParts::InspectWeapon(executable,context.weapon,context.weaponGeometry,reader,out))||
        (context.dualMagazineEject&&context.magazineDonorRef&&ResolveRef(context.magazineDonorRef)==context.magazineDonor&&
         WeaponParts::InspectWeapon(executable,context.magazineDonor,context.magazineDonorGeometry,reader,out));
}
struct ClipPrimitive {std::uintptr_t scene=0,source=0;unsigned clip=0;std::uint32_t handle=0;};
ClipPrimitive clipPrimitives[64]{};
bool Primitive(std::uint32_t handle,std::uintptr_t& out){if(handle&0x80000000u)out=handle&0x7fffffffu;
    else if(!handle||handle>0x100000||!Read(GameAddress::At(executable,0x4C3E08)+handle*4,out))return false;return out>=0x10000;}
std::uint32_t ClipOnly(const WeaponParts::Model& part,std::uintptr_t scene){
    for(const auto& cached:clipPrimitives)if(cached.scene==scene&&cached.source==part.primitive&&cached.clip==part.clipMask)return cached.handle;
    std::uint16_t type=0;unsigned count=0;std::uint32_t tableHandle=0;std::uintptr_t table=0;
    if(!Read(part.primitive+2,type)||type!=7||!Read(part.primitive+0x14,count)||!count||count>256||
       !Read(part.primitive+0x18,tableHandle)||!Primitive(tableHandle,table))return 0;
    std::uint32_t selected[256]{};unsigned total=0;
    for(unsigned i=0;i<count;++i){std::uint32_t handle=0,bone=0;std::uintptr_t sub=0;
        if(!Read(table+i*4,handle)||!Primitive(handle,sub)||!Read(sub+0x3C,bone))return 0;
        if(bone<31&&(part.clipMask&(1u<<bone)))selected[total++]=handle;
    }
    if(!total)return 0;
    ClipPrimitive* slot=nullptr;for(auto& cached:clipPrimitives)if(!cached.handle){slot=&cached;break;}if(!slot)return 0;
    // Small immutable primitive views remain alive until process exit. Native
    // draw caches can retain their tagged handles after an object is deleted.
    auto* bytes=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x3C+total*4,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if(!bytes||reinterpret_cast<std::uintptr_t>(bytes)>0x7fffffffu){if(bytes)VirtualFree(bytes,0,MEM_RELEASE);return 0;}
    SIZE_T read=0;if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(part.primitive),bytes,0x3C,&read)||read!=0x3C){VirtualFree(bytes,0,MEM_RELEASE);return 0;}
    const std::uint32_t taggedTable=std::uint32_t(reinterpret_cast<std::uintptr_t>(bytes+0x3C))|0x80000000u,zero=0;
    std::memcpy(bytes+0x14,&total,4);std::memcpy(bytes+0x18,&taggedTable,4);std::memcpy(bytes+0x1C,&zero,4);std::memcpy(bytes+0x38,&zero,4);
    std::memcpy(bytes+0x3C,selected,total*4);
    const std::uint16_t noEntry=0;std::memcpy(bytes+6,&noEntry,2);std::memcpy(bytes+8,&zero,4);
    for(unsigned a=0;a<3;++a){const float low=part.center[a]-part.size[a],high=part.center[a]+part.size[a];
        std::memcpy(bytes+0x20+a*4,&low,4);std::memcpy(bytes+0x2C+a*4,&high,4);}
    *slot={scene,part.primitive,part.clipMask,std::uint32_t(reinterpret_cast<std::uintptr_t>(bytes))|0x80000000u};
    Trace("clip-only native primitive",reinterpret_cast<std::uintptr_t>(bytes),total);return slot->handle;
}
bool InstallPart(std::uintptr_t object,std::uintptr_t source,const WeaponParts::Model& part,const Model& model){
    std::uintptr_t geom=0,modifier=0,sourceModifier=0;unsigned short count=0;
    if(!Read(object+0x84,modifier)||!modifier||!Read(source+0x84,sourceModifier)||modifier==sourceModifier||
       !Read(modifier+0x10,count)||count!=part.count||!Read(object+4,geom)||!geom)return false;
    const auto primitive=ClipOnly(part,model.scene);
    const unsigned variant=0;SIZE_T written=0;
    if(!primitive||!WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(object+0x50),&variant,4,&written)||written!=4)return false;
    reinterpret_cast<SetPrimitive>(GameAddress::At(executable,0x31DB0))(reinterpret_cast<void*>(geom),primitive);
    std::uint32_t applied=0;
    if(!Read(geom+0x68,applied)||applied!=primitive)return false;
    for(unsigned i=1;i<part.count;++i)
        reinterpret_cast<HideBone>(GameAddress::At(executable,0x115DE0))(reinterpret_cast<void*>(object),i,false);
    if(!Read(object+4,geom)||!geom||
       !WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(geom+0x30),model.center,12,&written)||written!=12||
       !WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(geom+0x40),model.halfExtents,12,&written)||written!=12)return false;
    // Ground01 inherits owner draw and weapon collision flags. A detached
    // submesh needs its own room assignment, with no weapon collision mesh.
    reinterpret_cast<Flag>(GameAddress::At(executable,0x34640))(reinterpret_cast<void*>(geom),false);
    reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),0u,0xffu);
    const auto disable=Method(object,0x114);unsigned flags=0;
    if(!disable)return false;
    reinterpret_cast<ClassMask>(disable)(reinterpret_cast<void*>(object),16u);
    return Read(geom+0x3C,flags)&&!(flags&0x2000ffu);
}
bool EffectBounds(std::uintptr_t mesh,const WeaponParts::Model* part,float* center,float* half){
    if(part&&(part->clipMask&(part->clipMask-1)))return false; // A paired assembly needs every visible native submesh.
    std::uintptr_t base=0,p=0;std::uint32_t handle=0,flags=0;std::uint16_t type=0;
    if(!Read(mesh+4,base)||!base||!Read(base+0x68,handle)||!Primitive(handle,p)||!Read(p+2,type)||type!=7||
       !Read(p+0xC,flags)||(flags&1))return false;
    float c[3]{},s[3]{};if(!Read(base+0x30,c)||!Read(base+0x40,s))return false;
    for(unsigned a=0;a<3;++a)if(!std::isfinite(c[a])||std::fabs(c[a])>100||!std::isfinite(s[a])||s[a]<=0||s[a]>30)return false;
    // Use the complete native dropped-magazine asset only when its height
    // matches the selected ordinary/extended clip. Never substitute a shell
    // or a short normal magazine for the upgraded model.
    if(part&&std::fabs(s[1]-part->magazine.size[1])>part->magazine.size[1]*.12f)return false;
    if(!part&&(s[1]<1.f||s[1]>12.f||s[0]>6.f||s[2]>6.f))return false;
    if(center)std::memcpy(center,c,12);if(half)std::memcpy(half,s,12);return true;
}
bool ActivateMessage(std::uint16_t& activate){
    std::uintptr_t name=0;std::uint32_t message=0;char text[9]{};
    if(!Read(GameAddress::At(executable,0x5A34C4),name)||!name||!Read(name,text)||std::strcmp(text,"Activate")||
       !Read(GameAddress::At(executable,0x5A34C8),message)||!message||message>=0xffff)return false;
    activate=std::uint16_t(message);return true;
}
std::uintptr_t Source(const ReloadGame::Context& context,std::uint16_t* activate=nullptr,bool* fullEffect=nullptr,
                      MeshSource source=MeshSource::LooseEffect,const WeaponParts::Model* inspected=nullptr){
    if(!executable||!ReloadProfiles::DetachableMagazine(context.weaponType)||ResolveRef(context.weaponRef)!=context.weapon)return 0;
    WeaponParts::Model part{};
    if(!inspected&&weaponParts&&Parts(context,part))inspected=&part;
    const auto fallback=[&]()->std::uintptr_t{
        if(!inspected||Method(inspected->ground,0x194)!=GameAddress::At(executable,0xE6670))return 0;
        if(activate&&*activate==0xffff&&!ActivateMessage(*activate))return 0;
        if(fullEffect)*fullEffect=false;return inspected->ground;
    };
    const bool installed=weaponParts&&source==MeshSource::InstalledWeapon;
    // Some retail pistols have no separate clip bone in their held mesh.
    // The exact template can still supply its stock dropped-magazine prop.
    const bool effectOnly=weaponParts&&!inspected&&context.weaponGeometry==context.weapon&&
        ReloadProfiles::MagazinePistol(context.weaponType);
    if(installed&&!activate&&!effectOnly)return fallback();
    std::uint32_t ref=0;std::uintptr_t table=0,control=0,array=0,container=0,locator=0,mesh=0;
    unsigned short count=0;
    if(!Read(context.weapon+0x50,ref))return fallback();const auto templ=ResolveRef(ref);
    if(!templ||!Read(templ,table)||!Read(table+0x338,control)||
       (control!=GameAddress::At(executable,0x2493B0)&&control!=GameAddress::At(executable,0x24C1D0)))return fallback();
    control=reinterpret_cast<Control>(control)(reinterpret_cast<void*>(templ),true);
    if(activate&&(!control||!Read(control+0x58,*activate)||*activate==0xffff)&&!ActivateMessage(*activate))return 0;
    if(installed&&!effectOnly)return fallback();
    if(!control||!Read(control+0x4C,count)||!count||count>512||!Read(control+0x64,array)||!array||
       !Read(array,container)||!Geom(container)||!Read(container+0x3C,locator)||!locator||
       !Read(locator+0x60,mesh)||!Geom(mesh))return fallback();
    if(effectOnly){
        if(!EffectBounds(mesh,nullptr,nullptr,nullptr))return 0;
        if(fullEffect)*fullEffect=true;
    }else if(weaponParts){
        if(!inspected)return 0;
        float half[3]{};
        // Use the same authored clip for carried and seated M14/SG552.
        // Loose effects on these rifles have their own roll and clip pivot.
        bool full=context.weaponType!=25&&context.weaponType!=27&&EffectBounds(mesh,inspected,nullptr,half);
        if(full&&(context.weaponType==5||context.weaponType==6)){
            const auto& clip=inspected->magazine.size;
            const auto close=[](float effect,float installed){return std::fabs(effect-installed)<=std::max(.4f,installed*.18f);};
            full=(close(half[0],clip[0])&&close(half[2],clip[2]))||(close(half[0],clip[2])&&close(half[2],clip[0]));
        }
        if(fullEffect)*fullEffect=full;
        if(!full)mesh=inspected->ground;}
    return Method(mesh,0x194)==GameAddress::At(executable,0xE6670)?mesh:0;

}
}
bool Initialize(std::uintptr_t base){if(executable)return base==executable;if(!base)return false;
    for(const auto& p:prefixes)if(!Signature(GameAddress::At(base,p.rva),p.bytes))return false;executable=base;return true;}
void SetLogger(Logger value){logger=value;}
bool LineClear(std::uintptr_t player,const float from[3],const float to[3]){
    const auto scene=Scene();if(!executable||!scene||Method(scene,0x264)!=GameAddress::At(executable,0xFD330)||!player)return false;
    struct Ray{float origin[3]{},delta[3]{},point[3]{},fraction=1;unsigned metadata[5]{},ref=0;float triangle[9]{};unsigned char enabled=1,pad[3]{};} ray;
    static_assert(sizeof(Ray)==0x68&&offsetof(Ray,ref)==0x3C);
    float length=0;for(unsigned a=0;a<3;++a){if(!std::isfinite(from[a])||!std::isfinite(to[a]))return false;ray.origin[a]=from[a];ray.delta[a]=to[a]-from[a];length+=ray.delta[a]*ray.delta[a];}
    if(length<1)return true;if(length>1e10f)return false;length=std::sqrt(length);
    std::uintptr_t geom=0;unsigned bits=0;if(!Read(player+4,geom)||!geom||!Read(geom+0x3C,bits))return false;
    const auto mask=bits&0x16u;if(mask)reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),0,mask);
    using Cast=bool(__thiscall*)(void*,Ray*,int,int,int,bool,bool);
    const bool hit=reinterpret_cast<Cast>(GameAddress::At(executable,0xFD330))(reinterpret_cast<void*>(scene),&ray,0,0x16,-1,true,true);
    if(mask)reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),mask,0);
    return !hit||(std::isfinite(ray.fraction)&&ray.fraction>=0&&ray.fraction<=1&&(1-ray.fraction)*length<=.5f);
}
void UseWeaponParts(bool value){weaponParts=value;}
static bool DescribeEffect(std::uintptr_t mesh,const WeaponParts::Model* part,Model& model){
    if(!EffectBounds(mesh,part,model.center,model.halfExtents))return false;
    model.weaponPart=model.fullEffect=true;std::memset(model.feedOffset,0,12);model.feedOffset[1]=model.halfExtents[1];
    const auto thin=model.halfExtents[0]<model.halfExtents[2]?0u:2u;
    std::memset(model.gripNormal,0,12);model.gripNormal[thin]=-1;
    model.gripHalfThickness=model.halfExtents[thin];
    model.gripHalfWidth=model.halfExtents[2-thin];
    model.gripLength[1]=1;
    if(part){
        const auto& clip=part->magazine.size;
        const auto& effect=model.halfExtents;
        // The loose effect and the installed clip may author their width on
        // different axes. Keep the same axis when the actual widths agree.
        const float straight=std::fabs(effect[0]-clip[0])+std::fabs(effect[2]-clip[2]);
        const float turned=std::fabs(effect[0]-clip[2])+std::fabs(effect[2]-clip[0]);
        model.receiverQuarterTurn=turned+.02f<straight;
    }
    return true;
}
static bool DescribePart(const ReloadGame::Context& context,const WeaponParts::Model& part,Model& model,MeshSource source){
    bool full=false;const auto mesh=source==MeshSource::LooseEffect?Source(context,nullptr,&full,source,&part):0;
    if(full)return DescribeEffect(mesh,&part,model);
    model.weaponPart=true;model.fullEffect=false;std::memcpy(model.center,part.center,12);std::memcpy(model.halfExtents,part.size,12);
    std::memcpy(model.feedOffset,part.feedOffset,12);
    model.pairedMagazine=part.pairedMagazine;std::memcpy(model.alternateFeedOffset,part.alternateFeedOffset,12);
    const auto thinAxis=part.magazine.size[0]<part.magazine.size[2]?0u:2u;
    float thin[3]{};thin[thinAxis]=1;
    constexpr float length[]{0,1,0};
    WeaponParts::Vector(length,part.clipRest.basis,model.gripLength);
    WeaponParts::Vector(thin,part.clipRest.basis,model.gripNormal);
    model.gripHalfThickness=part.magazine.size[thinAxis];
    model.gripHalfWidth=part.magazine.size[2-thinAxis];
    if(model.pairedMagazine){
        float side[3]{};thin[thinAxis]=0;thin[2-thinAxis]=1;
        WeaponParts::Vector(thin,part.clipRest.basis,side);
        model.gripHalfThickness=model.gripHalfWidth=0;
        for(unsigned a=0;a<3;++a){
            model.gripHalfThickness+=std::fabs(model.gripNormal[a])*part.size[a];
            model.gripHalfWidth+=std::fabs(side[a])*part.size[a];
        }
    }
    return true;
}
bool Describe(const ReloadGame::Context& context,Model& model,MeshSource source){
    WeaponParts::Model part{};
    if(!weaponParts)return false;
    if(Parts(context,part))return DescribePart(context,part,model,source);
    bool full=false;
    const auto mesh=Source(context,nullptr,&full,source);
    return full&&DescribeEffect(mesh,nullptr,model);
}
bool InspectInstalled(const ReloadGame::Context& context,WeaponParts::Model& parts,Model& model,bool& available){
    const bool valid=weaponParts&&Parts(context,parts);
    available=Scene()&&Source(context,nullptr,nullptr,MeshSource::InstalledWeapon,valid?&parts:nullptr);
    return valid&&DescribePart(context,parts,model,MeshSource::InstalledWeapon);
}
bool Available(const ReloadGame::Context& context,MeshSource source){return Scene()&&Source(context,nullptr,nullptr,source);}
std::uintptr_t SceneId(){return executable?Scene():0;}
bool Current(const Model& model){return executable&&model.ref&&model.object&&model.scene==Scene()&&ResolveRef(model.ref)==model.object&&Geom(model.object);}
bool CurrentPickup(const Model& model){
    unsigned owner=0,state=0;
    return model.borrowed&&Current(model)&&Read(model.object+0x58,owner)&&!owner&&
        Read(model.object+0x4C,state)&&state==1;
}
void SetPhysicsBridgeReady(bool ready){physicsBridgeReady=ready;}
bool CollisionVertices(std::uintptr_t body,float* vertices,unsigned& count){
    std::uintptr_t owner=0;if(!vertices||!Read(body+0x24,owner)||!owner)return false;
    Model selected{};AcquireSRWLockShared(&collisionLock);
    for(const auto& model:collisionModels)if(model.object==owner){selected=model;break;}
    ReleaseSRWLockShared(&collisionLock);
    const auto& model=selected;if((model.weaponPart||model.sceneItem)&&Current(model)){
        for(unsigned a=0;a<3;++a)if(!std::isfinite(model.center[a])||!std::isfinite(model.halfExtents[a])||
            model.halfExtents[a]<=0||model.halfExtents[a]>50)return false;
        for(unsigned corner=0;corner<8;++corner)for(unsigned a=0;a<3;++a)
            vertices[corner*3+a]=model.center[a]+model.halfExtents[a]*((corner&(1u<<a))?1.f:-1.f);
        count=8;Trace("native magazine collision hull",owner,count);return true;
    }
    return false;
}
bool Move(const Model& model,const ReloadGame::Transform& pose){
    if(!(model.sceneItem?CurrentPickup(model):Current(model))||!Valid(pose))return false;
    float root[3];for(unsigned a=0;a<3;++a)root[a]=pose.position[a]-CenterOffset(model,pose.basis,a);
    reinterpret_cast<SetTransform>(GameAddress::At(executable,0xE69A0))(reinterpret_cast<void*>(model.object),pose.basis,root);return Current(model);
}
bool Pose(const Model& model,ReloadGame::Transform& output){if(!RootPose(model,output))return false;
    for(unsigned a=0;a<3;++a)output.position[a]+=CenterOffset(model,output.basis,a);return Valid(output);}
bool Destroy(Model& model){if(!Current(model)||model.borrowed){model={};return false;}
    AcquireSRWLockExclusive(&collisionLock);
    for(auto& entry:collisionModels)if(entry.object==model.object&&entry.ref==model.ref)entry={};
    ReleaseSRWLockExclusive(&collisionLock);
    reinterpret_cast<Action>(GameAddress::At(executable,0xE5D20))(reinterpret_cast<void*>(model.object));model={};return true;}
bool Create(const ReloadGame::Context& context,const ReloadGame::Transform& pose,Model& output,MeshSource source){
    if(output.ref||output.object||!Valid(pose))return false;
    bool fullEffect=false;std::uint16_t activate=0xffff;const auto mesh=Source(context,&activate,&fullEffect,source),scene=Scene();if(!mesh||!scene)return false;
    // Duplicate alone leaves +0E below phase 5. MakeActive then queues that
    // unfinished object, triggering the ClassManager assertion at 461CA4 on
    // the next update. Native DuplicateInit sets its pose and calls DoInit,
    // including ClassInit/ClassInit2/PostClassInit/PostClassInit2, before use.
    const auto duplicate=reinterpret_cast<DuplicateInit>(Method(mesh,0x194));
    Trace("DuplicateInit begin",mesh);
    // The final argument is Recursive, not visibility. Some clip mesh roots
    // are groups: cloning only their root creates an invisible magazine.
    const auto object=reinterpret_cast<std::uintptr_t>(duplicate(reinterpret_cast<void*>(mesh),reinterpret_cast<void*>(scene),pose.basis,pose.position,"VR_ReloadMagazine",true));
    if(!object||object==mesh||!Geom(object))return false;
    unsigned char phase=0;
    if(!Read(object+0xE,phase)||phase!=5){Trace("REFUSED unfinished clone",object,phase);
        reinterpret_cast<Action>(GameAddress::At(executable,0xE5D20))(reinterpret_cast<void*>(object));return false;}
    Trace("DuplicateInit complete",object,phase);
    const auto ref=reinterpret_cast<Reference>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
    output={ref,object,scene,activate};output.weaponType=context.weaponType;
    std::uintptr_t geom=0;
    if(weaponParts&&!fullEffect){
        WeaponParts::Model part{};
        if(!Parts(context,part)||!Describe(context,output,source)||!InstallPart(object,part.ground,part,output)){
            Trace("REFUSED standalone clip mesh",object,phase);Destroy(output);return false;
        }
        Trace(part.magazine.name,object,phase);
    }else if(fullEffect){
        if(!Describe(context,output,source)||!Read(object+4,geom)||!geom){Destroy(output);return false;}
        // Clone the actual complete reload effect child, retaining all of its
        // native faces/materials/UVs. The held-gun clip mesh is open where it
        // was originally concealed by the grip.
        reinterpret_cast<Flag>(GameAddress::At(executable,0x34640))(reinterpret_cast<void*>(geom),false);
        // Pool children are normally inactive/invisible until their owner
        // spawns them. Our independent clone has no pool owner to wake it.
        reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),0u,0x24ffu);
        const auto disable=Method(object,0x114);if(!disable){Destroy(output);return false;}
        reinterpret_cast<ClassMask>(disable)(reinterpret_cast<void*>(object),16u);
        unsigned flags=0;if(!Read(geom+0x3C,flags)||(flags&0x2024ffu)){Destroy(output);return false;}
        Trace("complete native reload magazine",object,phase);
    }else if(Read(object+4,geom)&&geom){
        float center[3]{},size[3]{};
        if(Read(geom+0x30,center)&&Read(geom+0x40,size)){
            bool sane=true;for(unsigned a=0;a<3;++a)sane=sane&&std::isfinite(center[a])&&std::fabs(center[a])<10000&&std::isfinite(size[a])&&size[a]>0&&size[a]<50;
            if(sane){std::memcpy(output.center,center,sizeof(center));std::memcpy(output.halfExtents,size,sizeof(size));}
        }
    }
    if(!Current(output)||!Move(output,pose)){if(Current(output))Destroy(output);else output={};return false;}
    if(output.weaponPart){
        AcquireSRWLockExclusive(&collisionLock);
        Model* slot=nullptr;for(auto& entry:collisionModels)if(!entry.ref||!Current(entry)){slot=&entry;break;}
        if(slot)*slot=output;
        ReleaseSRWLockExclusive(&collisionLock);
        if(!slot){Trace("REFUSED collision registry full",object);Destroy(output);return false;}
    }
    if(const auto hide=Method(object,0xB0))reinterpret_cast<Flag>(hide)(reinterpret_cast<void*>(object),false);
    // Original SpawnClipAtMatPosSpeed enables dynamic bounds and room updates.
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E50))(reinterpret_cast<void*>(object),true);
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E60))(reinterpret_cast<void*>(object),true);
    if(const auto activate=Method(object,0x5C))reinterpret_cast<Action>(activate)(reinterpret_cast<void*>(object));
    Trace("activated",object,phase);
    return Current(output);
}
namespace {
// World ZItem ammo owns an actual display child. Its Main REF points into
// the item template and can even describe a different ammunition family.
std::uintptr_t PickupChild(std::uintptr_t owner){
    std::uintptr_t parent=0,child=0,last=0,childParent=0,object=0,locator=0;
    std::uint32_t handle=0;
    if(!Read(owner+4,parent)||!parent||!Read(owner+0x3C,child)||!child||
       !Read(owner+0x40,last)||last!=child||!Read(child+0x50,childParent)||childParent!=parent||
       !Read(child+0x60,object)||!object||!Read(object+4,locator)||locator!=child||
       !Read(child+0x68,handle)||!handle)return 0;
    return object;
}
bool PickupMeshBounds(std::uintptr_t object,bool sceneItem,bool child,Model& model){
    std::uintptr_t geom=0,primitive=0;
    std::uint32_t handle=0;float bounds[6]{};
    if(!Read(object+4,geom)||!geom||!Read(geom+0x68,handle)||!Primitive(handle,primitive)||!Read(primitive+0x20,bounds))return false;
    float center[3]{},extents[3]{};
    for(unsigned a=0;a<3;++a){
        center[a]=(bounds[a]+bounds[a+3])*.5f;extents[a]=(bounds[a+3]-bounds[a])*.5f;
        if(!std::isfinite(center[a])||!(extents[a]>=(sceneItem?0.f:.05f)&&extents[a]<30.f))return false;
    }
    if(child){
        // Bounds describe the mesh, which can be offset and rotated inside the
        // ZItem. Express its centre and dimensions in the item root's frame.
        float basis[9]{},position[3]{},rootCenter[3]{},rootExtents[3]{};
        if(!Read(geom,basis)||!Read(geom+0x24,position))return false;
        for(float value:basis)if(!std::isfinite(value)||std::fabs(value)>4.f)return false;
        for(unsigned a=0;a<3;++a){
            float offset=position[a],extent=0;
            for(unsigned axis=0;axis<3;++axis){
                const float coefficient=basis[(2-axis)*3+a];
                offset+=center[axis]*coefficient;extent+=extents[axis]*std::fabs(coefficient);
            }
            if(!std::isfinite(offset)||std::fabs(offset)>100.f||!(extent>=0&&extent<=50.f))return false;
            rootCenter[a]=offset;rootExtents[a]=extent;
        }
        std::memcpy(model.center,rootCenter,sizeof(rootCenter));
        std::memcpy(model.halfExtents,rootExtents,sizeof(rootExtents));
    }else{
        std::memcpy(model.center,center,sizeof(center));
        std::memcpy(model.halfExtents,extents,sizeof(extents));
    }
    return true;
}
}
bool InspectPickup(std::uint32_t ref,std::uintptr_t object,Model& next,bool sceneItem){
    next={};if(ResolveRef(ref)!=object||!Geom(object))return false;
    unsigned owner=0,state=0;int rounds=0;
    if(!Read(object+0x58,owner)||owner||!Read(object+0x4C,state)||state!=1)return false;
    if(!sceneItem&&(!Read(object+0x84,rounds)||rounds<=0||rounds>10000))return false;
    // Ammo templates are only 0xA4 bytes; +160 belongs to firearm templates.
    // Use the same verified RTTI dispatcher as world hover captions.
    using ItemType=int(__cdecl*)(void*);
    if(!sceneItem)next.ammoType=reinterpret_cast<ItemType>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(object));
    next.ref=ref;next.object=object;next.scene=Scene();next.borrowed=true;next.sceneItem=sceneItem;next.weaponPart=!sceneItem;
    std::uintptr_t geom=0;if(!Read(object+4,geom)||!geom||!Read(geom+0x30,next.center)||!Read(geom+0x40,next.halfExtents))return false;
    std::uint32_t mainRef=0;std::uintptr_t main=0;
    next.outlineObject=PickupChild(object);
    main=next.outlineObject;
    if(!main&&Read(object+0x5C,mainRef))main=ResolveRef(mainRef);
    // Use the displayed mesh for mission props even when their root has a
    // non-dummy collision bound. Stock ammunition keeps its usual shape.
    const bool dummy=next.halfExtents[0]>=49&&next.halfExtents[1]>=49&&next.halfExtents[2]>=49;
    const bool child=sceneItem&&next.outlineObject;
    if((child||dummy)&&(!main||!PickupMeshBounds(main,sceneItem,child,next))&&dummy){
        const float contact[]{1.5f,4.5f,2.5f};
        std::memset(next.center,0,12);std::memcpy(next.halfExtents,contact,12);
    }
    for(unsigned a=0;a<3;++a){
        auto& half=next.halfExtents[a];
        if(!std::isfinite(next.center[a])||std::fabs(next.center[a])>10000||!std::isfinite(half)||half<0||half>50)return false;
        if(sceneItem)half=std::max(half,.08f); // A card may have a planar authored mesh.
        else if(half<=0)return false;
    }
    unsigned length=0,thin=0;for(unsigned a=1;a<3;++a){if(next.halfExtents[a]>next.halfExtents[length])length=a;if(next.halfExtents[a]<next.halfExtents[thin])thin=a;}
    if(thin==length)thin=(length+1)%3;
    next.feedOffset[length]=next.halfExtents[length];next.fullEffect=true;
    next.gripNormal[thin]=-1;return true;
}
bool Adopt(const ReloadGame::Context& context,std::uint32_t ref,std::uintptr_t object,Model& output,bool sceneItem){
    Model next{};if(output.ref||!InspectPickup(ref,object,next,sceneItem))return false;
    std::uintptr_t base=0;
    if(!Read(object+4,base)||!base||!Read(base+0x3C,next.originalControls))return false;
    next.originalControlsValid=true;
    // QRigidBody's verified global message resolver makes scene ammunition
    // independent of a currently equipped pistol or that pistol's clip pool.
    if(!ActivateMessage(next.activate)&&(!Source(context,&next.activate)||next.activate==0xffff)){
        if(!sceneItem)return false;
    }
    if(!sceneItem){
        Model* slot=nullptr;AcquireSRWLockExclusive(&collisionLock);
        for(auto& entry:collisionModels)if(entry.borrowed&&entry.ref==ref&&entry.object==object&&entry.scene==next.scene){
            next.originalControls=entry.originalControls;next.originalControlsValid=entry.originalControlsValid;slot=&entry;break;}
        if(!slot)for(auto& entry:collisionModels)if(!entry.ref||!Current(entry)){slot=&entry;break;}
        if(slot)*slot=next;ReleaseSRWLockExclusive(&collisionLock);
        if(!slot||!PrepareDrop(next))return false;
    }
    if(!Suspend(next))return false;
    // Update room membership for the entity and its separately batched mesh.
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E50))(reinterpret_cast<void*>(object),true);
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E60))(reinterpret_cast<void*>(object),true);
    if(sceneItem&&next.outlineObject){
        std::uintptr_t locator=0;std::uint32_t original=0,updated=0;
        constexpr std::uint32_t dynamicRoom=0x40000u|0x4000u;
        if(Read(next.outlineObject+4,locator)&&locator&&Read(locator+0x3C,original)){
            const auto add=dynamicRoom&~original;
            if(add){
                reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(locator),add,0);
                if(Read(locator+0x3C,updated)){
                    next.carriedMeshLocator=locator;next.carriedMeshControls=add&updated;
                }
            }
        }
    }
    output=next;return true;
}
namespace {
std::uintptr_t CasingPool(std::uintptr_t itemTemplate){
    const auto method=Method(itemTemplate,0x338);
    if(method!=GameAddress::At(executable,0x2493B0)&&method!=GameAddress::At(executable,0x24C1D0))return 0;
    // Retail custom-template override ignores bClip for Silverballer and
    // returns +164 (the magazine) for BOTH values. Call the verified base
    // selector: false reads +168, the actual fired-shell pool, often absent.
    return reinterpret_cast<Control>(GameAddress::At(executable,0x2493B0))(reinterpret_cast<void*>(itemTemplate),false);
}
struct CartridgeLibrary {
    std::uintptr_t scene=0,locators=0,mesh[3]{},dart=0;
    unsigned index=0,capacity=0;
} cartridgeLibrary;
constexpr const char* cartridgeNames[]{"Cartridge_Pistol","Cartridge_Rifles","Cartridge_Shotgun"};
constexpr const char* cartridgeParents[]{"Cartridge_PistolEmpty","Cartridge_RifleEmpty","Cartridge_ShotgunEmpty"};
void SpawnCasing(std::uintptr_t pool,const ReloadGame::Context& context,const ReloadGame::Transform& pose,const float direction[3]){
    reinterpret_cast<SpawnShell>(GameAddress::At(executable,0x24CED0))(reinterpret_cast<void*>(pool),pose.basis,pose.position,direction,reinterpret_cast<void*>(context.weapon),false);
}
bool ValidEjection(const ReloadGame::Context& context,const ReloadGame::Transform& pose,const float direction[3]){
    if(!executable||!Valid(pose)||!direction||ResolveRef(context.weaponRef)!=context.weapon)return false;
    for(unsigned a=0;a<3;++a)if(!std::isfinite(direction[a])||std::fabs(direction[a])>2)return false;
    return true;
}
}
bool EjectCasing(const ReloadGame::Context& context,const ReloadGame::Transform& pose,const float direction[3]){
    if(!ReloadProfiles::EjectsCartridgeCase(context.weaponType,context.detachableUpgrade)||
       !ValidEjection(context,pose,direction))return false;
    std::uint32_t ref=0;
    const auto pool=Read(context.weapon+0x50,ref)?CasingPool(ResolveRef(ref)):0;
    unsigned short capacity=0,cursor=0,available=0;
    std::uintptr_t slots=0,slot=0;
    if(!pool||!Read(pool+0x4C,capacity)||!capacity||capacity>512||
       !Read(pool+0x50,cursor)||cursor>=capacity||!Read(pool+0x64,slots)||!slots||
       !Read(slots+cursor*sizeof(slot),slot)||!slot||!Read(pool+0x4E,available))return false;
    // The native impulse uses a source point offset from the casing and
    // pushes away from that point.
    const float towardSource[]{-direction[0],-direction[1],-direction[2]};
    SpawnCasing(pool,context,pose,towardSource);
    // The native routine can return before allocating a particle. A real
    // allocation decrements the free count, even when a one-slot pool wraps.
    unsigned short remaining=0;
    return Read(pool+0x4E,remaining)&&remaining==static_cast<unsigned short>(available-1);
}
void PrimeCartridgeMeshes(std::uintptr_t scene,bool needDart){
    if(!scene)return;
    auto& library=cartridgeLibrary;
    std::uintptr_t top=0,pool=0,locators=0;
    unsigned stride=0,capacity=0;
    if(!Read(GameAddress::At(executable,0x4BA0C0),top)||!Read(top+0xC,pool)||
       !Read(pool+4,stride)||stride!=0x70||!Read(pool+8,capacity)||capacity>100000||
       !Read(pool+0xC,locators)||!locators)return;
    if(scene!=library.scene||locators!=library.locators||capacity!=library.capacity){
        library={};
        library.scene=scene;library.locators=locators;library.capacity=capacity;
    }
    const auto complete=[&]{return library.mesh[0]&&library.mesh[1]&&library.mesh[2]&&(!needDart||library.dart);};
    if(library.index>=capacity||complete())return;
    const auto budget=RuntimeCost::Now()+500;
    const auto limit=library.index+std::min(384u,capacity-library.index);
    unsigned char block[128*0x70];
    while(library.index<limit){
        const unsigned count=std::min(128u,limit-library.index);
        SIZE_T copied=0;
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(locators+library.index*stride),
                              block,count*stride,&copied)||copied!=count*stride){
            library.index+=count;
            continue;
        }
        for(unsigned j=0;j<count;++j){
            if(j&&j%16==0&&RuntimeCost::Now()>=budget)return;
            ++library.index;
            const auto* entry=block+j*stride;std::uint32_t object=0,name=0,parent=0,primitive=0;
            std::memcpy(&primitive,entry+0x68,4);if(!primitive)continue;
            std::memcpy(&name,entry+0x6C,4);char label[28]{};
            if(!Read(name,label)||!std::memchr(label,0,sizeof(label)))continue;
            const bool dart=needDart&&!library.dart&&!std::strcmp(label,"Ground01");
            if(!dart&&std::strncmp(label,"Cartridge_",10))continue;
            std::memcpy(&object,entry+0x60,4);std::memcpy(&parent,entry+0x50,4);
            if(Method(object,0x194)!=GameAddress::At(executable,0xE6670))continue;
            std::uint32_t parentName=0;char group[28]{};
            if(!Read(parent+0x6C,parentName)||!Read(parentName,group)||!std::memchr(group,0,sizeof(group)))continue;
            if(dart&&(!std::strcmp(group,"Item_Dart_Tranquilizer_01")||!std::strcmp(group,"CC_Syringe_Anastetic_01")))
                library.dart=object;
            for(unsigned k=0;k<3;++k)if(!std::strcmp(label,cartridgeNames[k])&&!std::strcmp(group,cartridgeParents[k]))
                library.mesh[k]=object;
            if(complete())return;
        }
        if(RuntimeCost::Now()>=budget)return;
    }
}
bool CreateCartridge(int type,const ReloadGame::Transform& centre,Model& output,bool spent,float unitsPerMeter){
    if(output.ref||!Valid(centre)||!cartridgeLibrary.scene||Scene()!=cartridgeLibrary.scene)return false;
    const bool dart=ReloadProfiles::BreakAction(type);
    const unsigned family=ReloadProfiles::CartridgeFamily(type);
    const auto mesh=dart&&cartridgeLibrary.dart?cartridgeLibrary.dart:cartridgeLibrary.mesh[family];
    const auto method=Method(mesh,0x194);
    std::uintptr_t geom=0,primitive=0;std::uint32_t handle=0;std::uint16_t kind=0;
    float low[3]{},high[3]{};
    if(method!=GameAddress::At(executable,0xE6670)||!Read(mesh+4,geom)||!Read(geom+0x68,handle)||
       !Primitive(handle,primitive)||!Read(primitive+2,kind)||kind!=7||
       !Read(primitive+0x20,low)||!Read(primitive+0x2C,high))return false;
    Model model{};
    for(unsigned a=0;a<3;++a){
        const float bound=dart?30.f:12.f;
        if(!std::isfinite(low[a])||!std::isfinite(high[a])||low[a]>=high[a]||std::fabs(low[a])>bound||std::fabs(high[a])>bound)return false;
        model.center[a]=(low[a]+high[a])*.5f;model.halfExtents[a]=(high[a]-low[a])*.5f;
    }
    const unsigned lengthAxis=CasingFlight::LongAxis(model.halfExtents);
    // Map the longest local axis onto the supplied cartridge pose, whether
    // the mesh is leaving the chamber or lying in the supporting palm.
    constexpr float bindX[]{1,0,0,0,1,0,0,0,-1},bindY[]{0,1,0,0,0,-1,1,0,0};
    if(lengthAxis<2)std::memcpy(model.cartridgeBind,lengthAxis==0?bindX:bindY,sizeof(bindX));
    if(dart)for(unsigned a=0;a<3;++a)
        model.dartScale[a]=std::min(1.f,unitsPerMeter*(a==lengthAxis?.013f:.0025f)/model.halfExtents[a]);
    if(spent)model.cartridgeScale=CasingFlight::MeshScale(model.halfExtents,
        ReloadProfiles::AutomaticCaseLength(type)*unitsPerMeter);
    const auto scene=cartridgeLibrary.scene;
    const auto object=reinterpret_cast<std::uintptr_t>(reinterpret_cast<DuplicateInit>(method)(reinterpret_cast<void*>(mesh),
        reinterpret_cast<void*>(scene),centre.basis,centre.position,"VR_ReloadCartridge",false));
    unsigned char phase=0;
    if(!object||object==mesh||!Geom(object))return false;
    if(!Read(object+0xE,phase)||phase!=5){reinterpret_cast<Action>(GameAddress::At(executable,0xE5D20))(reinterpret_cast<void*>(object));return false;}
    model.object=object;model.scene=scene;model.weaponType=type;
    model.ref=reinterpret_cast<Reference>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
    if(!Current(model)||!Read(object+4,geom)||!MoveCartridge(model,centre)){
        reinterpret_cast<Action>(GameAddress::At(executable,0xE5D20))(reinterpret_cast<void*>(object));return false;
    }
    reinterpret_cast<Flag>(GameAddress::At(executable,0x34640))(reinterpret_cast<void*>(geom),false);
    reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),0u,0x24ffu);
    if(const auto hide=Method(object,0xB0))reinterpret_cast<Flag>(hide)(reinterpret_cast<void*>(object),false);
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E50))(reinterpret_cast<void*>(object),true);
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E60))(reinterpret_cast<void*>(object),true);
    if(const auto activate=Method(object,0x5C))reinterpret_cast<Action>(activate)(reinterpret_cast<void*>(object));
    output=model;
    if(!spent)Trace(dart?"Air Rifle dart":cartridgeNames[family],object,phase);
    return true;
}
bool MoveCartridge(const Model& model,const ReloadGame::Transform& centre){
    const bool bind=model.cartridgeBind[0]!=0||model.cartridgeBind[1]!=0||model.cartridgeBind[2]!=0;
    const bool dart=ReloadProfiles::BreakAction(model.weaponType);
    if(!bind&&model.cartridgeScale==1.f&&!dart)return Move(model,centre);
    auto root=centre;
    if(bind)for(unsigned axis=0;axis<3;++axis)for(unsigned a=0;a<3;++a)
        root.basis[(2-axis)*3+a]=centre.basis[a]*model.cartridgeBind[axis]+
            centre.basis[3+a]*model.cartridgeBind[3+axis]+centre.basis[6+a]*model.cartridgeBind[6+axis];
    for(auto& axis:root.basis)axis*=model.cartridgeScale;
    if(dart)for(unsigned a=0;a<3;++a)for(unsigned i=0;i<3;++i)
        root.basis[(2-a)*3+i]*=model.dartScale[a];
    return Move(model,root);
}
bool CreateLoadedCartridge(const ReloadGame::Context& c,const ReloadGame::Transform& centre,Model& output){
    const bool shell=ReloadProfiles::TubeLoading(c.weaponType,c.detachableUpgrade);
    const bool revolver=ReloadProfiles::ForType(c.weaponType).mechanism==ReloadLogic::Mechanism::Revolver;
    if(output.ref||(!shell&&!revolver)||!weaponParts||!Valid(centre)||ResolveRef(c.weaponRef)!=c.weapon)return false;
    std::uintptr_t ground=0;
    if(!Read(c.weapon+0x124,ground)||ground!=c.weaponGeometry||Method(ground,0x194)!=GameAddress::At(executable,0xE6670))return false;
    WeaponParts::Model part{};
    if(!WeaponParts::InspectMechanism(executable,ground,[](auto at,auto& value){return Read(at,value);},part))return false;
    const char* name=shell?"w_bone_shell":"w_bone_bullet_01";
    unsigned bone=0;WeaponParts::Definition def{};
    for(unsigned i=1;i<part.count;++i){
        if(!Read(part.definitions+i*sizeof(def),def))return false;
        if(!std::strcmp(def.name,name)){bone=i;break;}
    }
    WeaponParts::Bone bind{};
    if(!bone||!Read(part.rest+bone*sizeof(bind),bind)||!WeaponParts::Finite(bind))return false;
    auto model=Model{};
    model.scene=Scene();model.weaponType=c.weaponType;
    if(!model.scene)return false;
    std::memcpy(model.cartridgeBind,bind.basis,36);
    WeaponParts::Vector(def.center,bind.basis,model.center);
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(def.size[a])||def.size[a]<=0||def.size[a]>12)return false;
        model.center[a]+=bind.position[a];
        model.halfExtents[a]=std::fabs(bind.basis[6+a])*def.size[0]+
            std::fabs(bind.basis[3+a])*def.size[1]+std::fabs(bind.basis[a])*def.size[2];
    }
    part.clipMask=1u<<bone;
    std::memcpy(part.center,model.center,12);std::memcpy(part.size,model.halfExtents,12);
    if(!ClipOnly(part,model.scene))return false;
    const auto duplicate=reinterpret_cast<DuplicateInit>(GameAddress::At(executable,0xE6670));
    model.object=reinterpret_cast<std::uintptr_t>(duplicate(reinterpret_cast<void*>(ground),reinterpret_cast<void*>(model.scene),
        centre.basis,centre.position,"VR_LoadedCartridge",false));
    if(!model.object||model.object==ground)return false;
    unsigned char phase=0;
    if(!Read(model.object+0xE,phase)||phase!=5||!Geom(model.object)){
        reinterpret_cast<Action>(GameAddress::At(executable,0xE5D20))(reinterpret_cast<void*>(model.object));return false;
    }
    model.ref=reinterpret_cast<Reference>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(model.object));
    if(!Current(model)||!InstallPart(model.object,ground,part,model)||!MoveCartridge(model,centre)){
        reinterpret_cast<Action>(GameAddress::At(executable,0xE5D20))(reinterpret_cast<void*>(model.object));return false;
    }
    if(const auto hide=Method(model.object,0xB0))reinterpret_cast<Flag>(hide)(reinterpret_cast<void*>(model.object),false);
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E50))(reinterpret_cast<void*>(model.object),true);
    reinterpret_cast<Flag>(GameAddress::At(executable,0xE5E60))(reinterpret_cast<void*>(model.object),true);
    if(const auto activate=Method(model.object,0x5C))reinterpret_cast<Action>(activate)(reinterpret_cast<void*>(model.object));
    output=model;Trace(name,model.object,phase);
    return true;
}
bool PrepareDrop(const Model& model){
    if(!(model.sceneItem?CurrentPickup(model):Current(model)))return false;
    if(model.weaponPart&&!physicsBridgeReady){Trace("REFUSED missing magazine physics bridge",model.object);return false;}
    const auto find=reinterpret_cast<Find>(Method(model.object,0x100));if(!find)return false;
    Trace("rigid body begin",model.object);
    auto body=find(reinterpret_cast<void*>(model.object),"QRigidBody");
    if(!body&&model.sceneItem){
        if(!physicsBridgeReady)return false;
        AcquireSRWLockExclusive(&collisionLock);
        Model* slot=nullptr;
        for(auto& entry:collisionModels)
            if(entry.ref==model.ref&&entry.object==model.object&&entry.scene==model.scene){slot=&entry;break;}
        if(!slot)for(auto& entry:collisionModels)if(!entry.ref||!Current(entry)){slot=&entry;break;}
        if(slot)*slot=model;
        ReleaseSRWLockExclusive(&collisionLock);
        if(!slot)return false;
    }
    if(!body){const auto add=reinterpret_cast<Find>(Method(model.object,0x108));if(add)add(reinterpret_cast<void*>(model.object),"ZGEOM_QRigidBody");
        body=find(reinterpret_cast<void*>(model.object),"QRigidBody");}
    std::uintptr_t table=0;if(!body||!Read(body,table)||table!=GameAddress::At(executable,0x381D24))return false;
    unsigned char status=0;
    if(!Read(body+0xE8,status)||!(status&1)||!Method(model.object,0x130)||model.activate==0xffff)return false;
    // New CRigidBody defaults to RemoveAfterUse (0x08). Our magazine is a
    // persistent pickup, so sleeping on the floor must not delete its owner.
    status&=static_cast<unsigned char>(~8u);SIZE_T written=0;
    return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(body+0xE8),&status,1,&written)&&written==1;
}
bool Suspend(const Model& model){
    if(!(model.sceneItem?CurrentPickup(model):Current(model)))return false;
    const auto find=reinterpret_cast<Find>(Method(model.object,0x100));if(!find)return false;
    const auto body=find(reinterpret_cast<void*>(model.object),"QRigidBody");std::uintptr_t table=0,owner=0;
    // A freshly drawn owned spare has not been dropped yet and legitimately
    // has no body. It still must follow the hand. Borrowed scene items are
    // required to have the body registered by Adopt/PrepareDrop.
    if(!body)return !model.borrowed||model.sceneItem;
    if(!body||!Read(body,table)||table!=GameAddress::At(executable,0x381D24)||!Read(body+0x24,owner)||owner!=model.object)return false;
    unsigned char status=0;if(!Read(body+0xE8,status))return false;
    // Disable calls ZItem::OnMoved even for an already inactive body. Only
    // transition active physics; repeated holds must not enqueue extra work.
    if(!(status&2))return true;
    reinterpret_cast<Action>(GameAddress::At(executable,0x1741A0))(reinterpret_cast<void*>(body));
    Trace("held existing native magazine",model.object);return Current(model);
}
bool Drop(const Model& model,const float velocity[3]){const float angular[3]{};return DropMotion(model,velocity,angular);}
bool RegisterThrow(const Model& model,std::uintptr_t player){
    if(!player||!Current(model))return false;
    const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll");
    const auto registerFlight=hands?reinterpret_cast<ThrowFlightBridge::Register>(GetProcAddress(hands,"BloodMoneyHands_RegisterThrownGeometry")):nullptr;
    const bool registered=registerFlight&&registerFlight(ThrowFlightBridge::Version,static_cast<std::uint32_t>(player),model.ref,static_cast<std::uint32_t>(model.object));
    Trace(registered?"throw flight registered":"throw flight native fallback",model.object,model.ref);
    return registered;
}
bool DropMotion(const Model& model,const float velocity[3],const float angular[3],float stepSeconds){
    if(!velocity||!angular)return false;for(unsigned a=0;a<3;++a)if(!std::isfinite(velocity[a])||!std::isfinite(angular[a]))return false;
    const float step=std::isfinite(stepSeconds)?std::clamp(stepSeconds,.002f,.05f):.016f;
    ReloadGame::Transform pose{};if(!RootPose(model,pose)||!PrepareDrop(model))return false;
    const auto find=reinterpret_cast<Find>(Method(model.object,0x100));
    const auto body=find(reinterpret_cast<void*>(model.object),"QRigidBody");
    const auto send=reinterpret_cast<Send>(Method(model.object,0x130));
    if(!send||model.activate==0xffff)return false;
    // Activate initializes the particles at this world transform. Calling
    // SetVelocity alone would leave an uninitialized/stationary rigid body.
    send(reinterpret_cast<void*>(model.object),model.activate,nullptr,nullptr);
    // Scene ZItems retain their native room/spatial links. Clearing their
    // low control byte made native pickup assert at 4341D0 after a drop.
    if(model.weaponPart&&!model.borrowed){std::uintptr_t geom=0;if(!Read(model.object+4,geom)||!geom)return false;
        reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geom),0u,0xffu);}
    Velocity packet{};std::memcpy(packet.mat,pose.basis,36);
    ThrowMotion::PreviousRotation(pose.basis,{angular[0],angular[1],angular[2]},step,packet.oldMat);
    for(unsigned a=0;a<3;++a){packet.pos[a]=pose.position[a];packet.oldPos[a]=pose.position[a]-velocity[a]*step;}
    const auto& carrier=ElevatorTransport::current;
    {
        using Refresh=void(__thiscall*)(void*);reinterpret_cast<Refresh>(GameAddress::At(executable,0x1743F0))(reinterpret_cast<void*>(body));
        unsigned attached=0;if(carrier.previous.ref&&Read(body+0xEC,attached)&&attached==carrier.previous.ref)
            for(unsigned a=0;a<3;++a)packet.oldPos[a]+=carrier.velocity[a]*step*carrier.units;
    }
    reinterpret_cast<SetVelocity>(GameAddress::At(executable,0x174340))(reinterpret_cast<void*>(body),&packet);
    // Independent magazine clones inherit shell-effect sound suppression.
    // Restore native contact event 0x11 (CRigidBody::PlaySound), retaining the
    // engine's elevator suppression. Scene items keep their own sound policy.
    if(!model.borrowed&&(model.weaponPart||model.fullEffect)){unsigned elevator=0;unsigned char status=0;
        if(Read(body+0xEC,elevator)&&!elevator&&Read(body+0xE8,status)){
            status|=0x10;const unsigned char allow=0;SIZE_T n=0;
            WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(body+0xE8),&status,1,&n);
            WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(body+0xF0),&allow,1,&n);
        }
    }
    const bool ready=Current(model);
    Trace(ready?"rigid body ready":"REFUSED rigid body activation",model.object);
    return ready;
}
bool PrepareCollection(const Model& model){
    if(!model.borrowed||!model.originalControlsValid||!Suspend(model))return false;
    std::uintptr_t base=0;std::uint32_t current=0;
    if(!Read(model.object+4,base)||!base||!Read(base+0x3C,current))return false;
    // Only our physical/draw low byte belongs to this adapter. High bits,
    // especially 20000000 (queued native update), belong to the engine.
    // Restoring the entire saved word left a live queue entry with its flag
    // cleared and asserted in the next buffer drain at retail 460DBC.
    const auto add=(model.originalControls&~current)&0xffu,remove=(current&~model.originalControls)&0xffu;
    if(add||remove)reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(base),add,remove);
    if(model.carriedMeshControls&&PickupChild(model.object)==model.outlineObject){
        std::uintptr_t locator=0;
        if(Read(model.outlineObject+4,locator)&&locator==model.carriedMeshLocator)
            reinterpret_cast<Controls>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(locator),0,model.carriedMeshControls);
    }
    Trace("scene item native controls restored",model.object);return Current(model);
}
}
