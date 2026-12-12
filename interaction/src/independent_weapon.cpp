#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "independent_weapon.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>

static_assert(sizeof(void*)==4,"Independent native weapons require x86");
namespace IndependentWeapon { namespace {
using ResolveFn=std::uintptr_t (__cdecl*)(std::uint32_t);
using RefFn=std::uint32_t (__thiscall*)(void*);
using CreateFn=std::uintptr_t (__thiscall*)(void*,void*,std::uint32_t,bool,bool);
using UpgradeFn=void (__thiscall*)(void*,char);
using CountFn=void (__thiscall*)(void*,int);
using ChamberFn=void (__thiscall*)(void*,bool);
using StateFn=bool (__thiscall*)(void*,int,void*);
using DestroyFn=void (__thiscall*)(void*);
std::uintptr_t executable=0;
ResolveFn resolve=nullptr;RefFn reference=nullptr;CreateFn create=nullptr;
UpgradeFn upgrades=nullptr;CountFn setCount=nullptr;ChamberFn setChamber=nullptr;
StateFn setState=nullptr;DestroyFn destroy=nullptr;CountFn restoreClip=nullptr;
struct Prefix {std::uintptr_t rva;const char* hex;};
constexpr Prefix prefixes[]{
    {0xE5BE0,"a1c0a08b0085c07501cc8b442404"},{0xE5BC0,"a1c0a08b0085c07501cc51"},
    {0x114100,"8b15200882008b82b80000008b90900000008954"},
    {0x1139D0,"56578bf98b07ff90540200008b0d200882008b89"},
    {0x2505E0,"568bf18b0657ff907402000085c07501cc"},
    {0x24C590,"568bf18b06ff90bc02000085c07423"},
    {0x2D1350,"8b442404898194000000c20400"},
    {0x10FAE0,"568bf18b06ff90f002000085c07413"},
    {0x114C70,"568bf18b464c578b7c240c3bf80f841c010000"},
    {0xE5D20,"568bf185f6743a8b4e04e811c9f4ff85c07410"}
};
template<class T> bool Read(std::uintptr_t at,T& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
    reinterpret_cast<const void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
unsigned Nibble(char c){return c<='9'?unsigned(c-'0'):unsigned(c-'a'+10);}
bool Signature(std::uintptr_t at,const char* hex){
    unsigned char actual[64]{},expected[64]{};
    const auto length=std::strlen(hex);if(length%2||length/2>sizeof(actual))return false;
    for(unsigned i=0;i<length/2;++i){
        if(!Read(at+i,actual[i]))return false;
        expected[i]=static_cast<unsigned char>(Nibble(hex[2*i])<<4|Nibble(hex[2*i+1]));}
    return GameSignature::MatchAddress(at,actual,expected,length/2);
}
bool Ready(){std::uintptr_t refs=0;return executable&&Read(GameAddress::At(executable,0x4BA0C0),refs)&&refs;}
bool IsWeapon(std::uintptr_t object,bool* custom=nullptr){
    std::uintptr_t table=0;
    if(!object||!Read(object,table)||(table!=GameAddress::At(executable,0x3985CC)&&table!=GameAddress::At(executable,0x39AC7C)))return false;
    if(custom)*custom=table==GameAddress::At(executable,0x39AC7C);return true;
}
bool IsTemplate(std::uintptr_t object){
    std::uintptr_t table=0;int type=0;
    // RTTI ZHM3ItemTemplateWeapon/CustomTemplate. Native +300 (64D8D0)
    // returns +160; type2 is the physical Silverballer, type3 its aggregate.
    return object&&Read(object,table)&&(table==GameAddress::At(executable,0x399F54)||table==GameAddress::At(executable,0x39A30C))&&
        Read(object+0x160,type)&&type==2;
}
bool Same(std::uint32_t ref,std::uintptr_t object){return ref&&Ready()&&resolve(ref)==object;}
bool CurrentTemplate(const Snapshot& s){return Same(s.templateRef,s.templateObject)&&IsTemplate(s.templateObject);}
bool CurrentSource(const Snapshot& s){
    if(!s.sourceRef)return !s.sourceObject;
    std::uint32_t templ=0;int count=0;unsigned char chamber=0,reload=0,chambering=0;
    return Same(s.sourceRef,s.sourceObject)&&IsWeapon(s.sourceObject)&&Read(s.sourceObject+0x50,templ)&&templ==s.templateRef&&
        Read(s.sourceObject+0x94,count)&&count==s.count&&Read(s.sourceObject+0x98,chamber)&&bool(chamber)==s.chamber&&
        Read(s.sourceObject+0xA1,reload)&&!reload&&Read(s.sourceObject+0xA2,chambering)&&!chambering;
}
}
bool Initialize(std::uintptr_t base){
    if(executable)return base==executable;
    if(!base)return false;for(const auto& p:prefixes)if(!Signature(GameAddress::At(base,p.rva),p.hex))return false;
    executable=base;resolve=reinterpret_cast<ResolveFn>(GameAddress::At(base,0xE5BE0));reference=reinterpret_cast<RefFn>(GameAddress::At(base,0xE5BC0));
    create=reinterpret_cast<CreateFn>(GameAddress::At(base,0x114100));upgrades=reinterpret_cast<UpgradeFn>(GameAddress::At(base,0x2505E0));
    setCount=reinterpret_cast<CountFn>(GameAddress::At(base,0x2D1350));setChamber=reinterpret_cast<ChamberFn>(GameAddress::At(base,0x10FAE0));
    setState=reinterpret_cast<StateFn>(GameAddress::At(base,0x114C70));restoreClip=reinterpret_cast<CountFn>(GameAddress::At(base,0x24C590));destroy=reinterpret_cast<DestroyFn>(GameAddress::At(base,0xE5D20));return true;
}
bool CaptureTemplate(std::uintptr_t templateObject,Snapshot& output){
    output={};if(!Ready()||!IsTemplate(templateObject))return false;
    const auto ref=reference(reinterpret_cast<void*>(templateObject));if(!Same(ref,templateObject))return false;
    output.templateRef=ref;output.templateObject=templateObject;return true;
}
bool Capture(std::uint32_t sourceRef,Snapshot& output){
    output={};if(!Ready()||!sourceRef)return false;
    const auto object=resolve(sourceRef);std::uint32_t templateRef=0;unsigned char chamber=0;
    if(!IsWeapon(object)||!Read(object+0x50,templateRef)||!templateRef||
       !CaptureTemplate(resolve(templateRef),output))return false;
    output.sourceRef=sourceRef;output.sourceObject=object;
    if(!Read(object+0x94,output.count)||output.count<0||output.count>10000||!Read(object+0x98,chamber))return false;
    output.chamber=chamber!=0;return (!output.chamber||output.count>0)&&CurrentSource(output);
}
bool Destroy(Instance& instance){
    if(!instance.ref&&!instance.object)return true;
    std::uint32_t owner=0;
    if(!Same(instance.ref,instance.object)||!IsWeapon(instance.object)||!Read(instance.object+0x58,owner)||owner)return false;
    // ZGEOM::DeleteGeom 4E5D20 unlinks the geometry, deregisters its exact ZREF,
    // then invokes its destructor. Never delete an inventory or recycled item.
    const auto ref=instance.ref;destroy(reinterpret_cast<void*>(instance.object));
    if(Ready()&&resolve(ref))return false;
    instance={};return true;
}
bool Create(const Snapshot& s,Instance& output){
    if(output.ref||output.object||s.count<0||s.count>10000||(s.chamber&&!s.count)||
       !CurrentTemplate(s)||!CurrentSource(s))return false;
    std::uintptr_t system=0,engine=0,scene=0;
    if(!Read(GameAddress::At(executable,0x420820),system)||!system||!Read(system+GameLayout::SystemEngineOffset(),engine)||!engine||
       !Read(engine+0x90,scene)||!scene)return false;
    // The exact factory used by 5FB890, before that routine marks byte120 and
    // registers proxies in player+1144. Constructor650260 leaves byte120=0.
    const auto object=create(reinterpret_cast<void*>(s.templateObject),reinterpret_cast<void*>(scene),0x4954454D,false,false);
    if(!object||object==s.sourceObject||!IsWeapon(object))return false;
    const auto ref=reference(reinterpret_cast<void*>(object));if(!Same(ref,object)||ref==s.sourceRef)return false;
    output={ref,object};const auto rollback=[&]{Destroy(output);return false;};
    bool custom=false;std::uint32_t templ=0,owner=0;unsigned char proxy=0;
    if(!IsWeapon(object,&custom)||!Read(object+0x50,templ)||templ!=s.templateRef||
       !Read(object+0x58,owner)||owner||!Read(object+0x120,proxy)||proxy)return rollback();
    // 6505E0 restores the loadout's native upgrades from data+6970 by template
    // name. Param1 is the ordinary independent type2 path (5FF625/6B2E31).
    if(custom){
        // ApplyUpgrades replays scripts against the SHARED ammo template.
        // Its magazine-size modifier compounds on every clone (18->36->72).
        // The loadout/proxies already upgraded that template: retain its exact
        // capacity while applying per-instance visuals, silencer and lasers.
        std::uint32_t ammoRef=0,afterAmmoRef=0;std::uintptr_t ammo=0,ammoTable=0;int capacity=0;
        if(!Read(object+0x90,ammoRef)||!(ammo=resolve(ammoRef))||!Same(ammoRef,ammo)||
           !Read(ammo,ammoTable)||ammoTable!=GameAddress::At(executable,0x398F14)||!Read(ammo+0x74,capacity)||
           capacity<1||capacity>100)return rollback();
        upgrades(reinterpret_cast<void*>(object),1);
        if(!Same(ref,object)||!CurrentTemplate(s)||!Same(ammoRef,ammo)||
           !Read(object+0x90,afterAmmoRef)||afterAmmoRef!=ammoRef)return rollback();
        restoreClip(reinterpret_cast<void*>(object),capacity);
        int restored=0;
        if(!Same(ammoRef,ammo)||!Read(ammo+0x74,restored)||restored!=capacity)return rollback();
    }
    if(!Same(ref,object)||!CurrentTemplate(s))return rollback();
    setCount(reinterpret_cast<void*>(object),s.count);setChamber(reinterpret_cast<void*>(object),s.chamber);
    if(!setState(reinterpret_cast<void*>(object),2,nullptr)||!Same(ref,object))return rollback();
    int count=0,state=0;unsigned char chamber=0;
    if(!Read(object+0x94,count)||count!=s.count||!Read(object+0x98,chamber)||bool(chamber)!=s.chamber||
       !Read(object+0x4C,state)||state!=2||!Read(object+0x58,owner)||owner||!Read(object+0x120,proxy)||proxy)return rollback();
    return true;
}
}
