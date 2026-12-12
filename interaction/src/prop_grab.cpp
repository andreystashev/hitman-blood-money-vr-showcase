#include "../../src/runtime_paths.hpp"
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "prop_grab.hpp"
#include <windows.h>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <cctype>

static_assert(sizeof(void*)==4,"Native scene props require x86");
namespace PropGrab {namespace {
using namespace PropGrip;
std::uintptr_t executable=0;
bool configured=false;float radius=.35f;
char allowed[256]="bottle,cup,mug,glass,coffee,soda,chopping,cutting";
FILE* logFile=nullptr;
Stats stats{};SRWLOCK lock=SRWLOCK_INIT;
Engine engine;
template<class T> bool ReadAt(std::uintptr_t p,T& out){SIZE_T n=0;return p&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(p),&out,sizeof(out),&n)&&n==sizeof(out);}
bool Entry(std::uintptr_t p,unsigned slot,unsigned rva){std::uintptr_t table=0,fn=0;return ReadAt(p,table)&&table&&ReadAt(table+slot,fn)&&fn==GameAddress::At(executable,rva);}
bool Prefix(unsigned rva,const char* hex){unsigned char actual[64]{};const auto count=std::strlen(hex)/2;SIZE_T n=0;
    if(count>sizeof(actual)||!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(GameAddress::At(executable,rva)),actual,count,&n)||n!=count)return false;
    const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    for(std::size_t i=0;i<count;++i)if(unsigned(actual[i])!=GameSignature::Byte(rva+i,(digit(hex[2*i])<<4)|digit(hex[2*i+1])))return false;return true;
}
using ResolveFn=std::uintptr_t (__cdecl*)(std::uint32_t);
using RefFn=std::uint32_t (__thiscall*)(void*);
using FindFn=std::uintptr_t (__thiscall*)(void*,const char*);
using BodyFn=void (__thiscall*)(void*);
using PoseFn=void (__thiscall*)(void*,const float*,const float*);
struct Velocity {float oldBasis[9],basis[9],oldPosition[3],position[3];};
static_assert(sizeof(Velocity)==0x60,"Native rigid body release ABI");
static_assert(offsetof(Velocity,oldPosition)==0x48&&offsetof(Velocity,position)==0x54,"Native previous/current particle order");
using VelocityFn=void (__thiscall*)(void*,const Velocity*);
ResolveFn resolve=nullptr;RefFn reference=nullptr;FindFn find=nullptr;
BodyFn disable=nullptr,enable=nullptr,setup=nullptr,refreshCarrier=nullptr;PoseFn setRoot=nullptr;VelocityFn setVelocity=nullptr;
bool References(){std::uintptr_t p=0;return ReadAt(GameAddress::At(executable,0x4BA0C0),p)&&p;}
// Native SetupTransform/SetVelocity access particles 1..4 in CPS at body+34.
// Validate that buffer before any native physics call, independently of flags.
bool Particles(std::uintptr_t body){std::uintptr_t points=0;
    if(!ReadAt(body+0x38,points)||!points)return false;
    for(unsigned i=1;i<=4;++i){float position[3]{};
        if(!ReadAt(points+i*0x34+0xC,position))return false;
        for(float value:position)if(!std::isfinite(value)||std::abs(value)>1e7f)return false;}
    return true;
}
bool ObjectId(std::uintptr_t object,std::uint32_t& id){std::uintptr_t table=0,fn=0;unsigned char code[6]{};
    if(!ReadAt(object,table)||!table||!ReadAt(table+0x34,fn)||fn<GameAddress::At(executable,0x1000)||fn>=GameAddress::At(executable,0x350000)||!ReadAt(fn,code)||code[5]!=0xc3)return false;
    unsigned value=0;std::memcpy(&value,code+1,4);
    if(code[0]==0xb8){id=value;return id!=0;}
    return code[0]==0xa1&&value>=0x750000&&value<0x9c0000&&ReadAt(executable+value-0x400000,id)&&id;
}
bool Derived(std::uintptr_t object,unsigned rva){unsigned id=0,wanted=0,mask=0;
    return ObjectId(object,id)&&ReadAt(GameAddress::At(executable,rva),wanted)&&wanted&&ReadAt(GameAddress::At(executable,rva)+4,mask)&&mask&&(id&mask)==wanted;}
std::uintptr_t FindEvent(std::uintptr_t object,const char* name){return Entry(object,0x100,0xE6FC0)?find(reinterpret_cast<void*>(object),name):0;}
// Bounded, read-only hierarchy composition avoids recursive renderer/animation calls.
bool World(std::uintptr_t object,Pose& out){std::uintptr_t base=0,seen[32]{};
    if(!ReadAt(object+4,base)||!base)return false;
    out={};unsigned depth=0;
    while(base){if(depth==32)return false;for(unsigned i=0;i<depth;++i)if(seen[i]==base)return false;seen[depth++]=base;
        Pose local{};if(!ReadAt(base,local.basis)||!ReadAt(base+0x24,local.position)||!Good(local))return false;
        out=Place(out,local);if(!ReadAt(base+0x50,base))return false;}
    return Good(out);
}
void Name(std::uintptr_t object,char (&name)[96]){name[0]=0;std::uintptr_t base=0,text=0;
    if(!ReadAt(object+4,base)||!base||!ReadAt(base+0x6C,text)||!text)return;
    for(unsigned i=0;i<95;++i){char c=0;if(!ReadAt(text+i,c)||!c){name[i]=0;return;}
        name[i]=c>=32?static_cast<char>(std::tolower(static_cast<unsigned char>(c))):'_';}name[95]=0;
}
bool Allowed(const char* name){
    for(const char* blocked:{"door","window","mirror","container","trash","barrel","wall"})if(std::strstr(name,blocked))return false;
    const char* start=allowed;
    while(*start){const auto end=std::strchr(start,',');const auto size=end?static_cast<std::size_t>(end-start):std::strlen(start);char token[64]{};
        if(size&&size<sizeof(token)){std::memcpy(token,start,size);if(std::strstr(name,token))return true;}
        if(!end)break;start=end+1;}
    return false;
}
struct Native final:Adapter {
    float scale=100;
    std::uintptr_t root=0,scannedRoot=0;std::uint32_t scannedAt=0;
    std::vector<std::uint32_t> refs;
    bool Scene(std::uintptr_t player){std::uintptr_t data=0,live=0,sys=0,manager=0;
        root=0;return executable&&References()&&ReadAt(GameAddress::At(executable,0x42083C),data)&&data&&ReadAt(data+0xA40,live)&&live==player&&
            ReadAt(GameAddress::At(executable,0x420820),sys)&&sys&&ReadAt(sys+GameLayout::SystemEngineOffset(),manager)&&manager&&ReadAt(manager+0x90,root)&&root;}
    void Scan(std::uint32_t now){
        if(scannedRoot==root&&now-scannedAt<1000)return;scannedAt=now;scannedRoot=root;refs.clear();stats.scanned=stats.physical=stats.eligible=0;
        std::uintptr_t buffer=0,pool=0,locators=0;unsigned capacity=0;
        if(!Derived(root,0x572984)||!ReadAt(GameAddress::At(executable,0x4BA0C0),buffer)||!ReadAt(buffer+0xC,pool)||!pool||
           !ReadAt(pool+0xC,locators)||!locators||!ReadAt(pool+8,capacity)||capacity<1||capacity>65535)return;
        std::vector<std::uintptr_t> groups{root};unsigned char visited[8192]{};unsigned visits=0;
        for(std::size_t head=0;head<groups.size()&&visits<65535;++head){std::uintptr_t p=0;if(!ReadAt(groups[head]+0x3C,p))continue;
            while(p&&visits<65535){if(p<locators||(p-locators)%0x70)break;const auto i=(p-locators)/0x70;
                if(i>=capacity||(visited[i/8]&(1u<<(i%8))))break;visited[i/8]|=1u<<(i%8);++visits;
                std::uintptr_t object=0;unsigned short next=0;if(!ReadAt(p+0x60,object)||!ReadAt(p+0x5E,next))break;
                if(Derived(object,0x572984))groups.push_back(object);
                else if(object&&Entry(object,0x100,0xE6FC0)&&Entry(object,0x9C,0xE69A0)){
                    const auto ref=reference(reinterpret_cast<void*>(object));
                    if(ref&&resolve(ref)==object&&refs.size()<4096&&std::find(refs.begin(),refs.end(),ref)==refs.end())refs.push_back(ref);
                }
                p=next?locators+(next-1)*0x70:0;
            }
        }
        stats.scanned=static_cast<unsigned>(refs.size());
    }
    // reason: 1 no physics, 2 excluded type, 3 name filter, 4 uninitialized/inactive physics, 5 protected event.
    unsigned Describe(std::uint32_t ref,Token& token,Pose& pose,char (&name)[96]){
        const auto object=resolve(ref);if(!object||!Entry(object,0x100,0xE6FC0)||!Entry(object,0x9C,0xE69A0)||!World(object,pose))return 6;
        Name(object,name);token={ref,object,FindEvent(object,"QRigidBody"),root};
        if(Derived(object,0x59BF50)||Derived(object,0x57BD60)||Derived(object,0x572984))return 2;
        if(!token.body)return 1;
        std::uintptr_t table=0,owner=0;unsigned char flags=0;
        if(!ReadAt(token.body,table)||table!=GameAddress::At(executable,0x381D24)||!ReadAt(token.body+0x24,owner)||owner!=object||
           !ReadAt(token.body+0xE8,flags)||(flags&3)!=3||!Particles(token.body))return 4;
        if(!Allowed(name))return 3;
        if(FindEvent(object,"BodyContainer")||FindEvent(object,"Inventory"))return 5;
        return 0;
    }
    bool Identity(const Token& t){std::uintptr_t table=0,owner=0;unsigned char flags=0;
        return t.scene==root&&root&&References()&&t.ref&&resolve(t.ref)==t.object&&FindEvent(t.object,"QRigidBody")==t.body&&
            ReadAt(t.body,table)&&table==GameAddress::At(executable,0x381D24)&&ReadAt(t.body+0x24,owner)&&owner==t.object&&
            ReadAt(t.body+0xE8,flags)&&(flags&3)==1&&Particles(t.body)&&Entry(t.object,0x9C,0xE69A0);}
    bool Find(const Frame& f,int hand,Token& found,Pose& pose)override{
        Scan(f.tick);float best=f.radius*f.radius*f.scale*f.scale,nearest=1e30f;bool result=false;
        stats.nearestRef=0;stats.nearestMeters=-1;stats.nearestName[0]=0;stats.nearestTypeId=0;
        unsigned physical=0,eligible=0;
        for(auto ref:refs){Token t{};Pose p{};char name[96]{};const unsigned reason=Describe(ref,t,p,name);
            if(reason==6)continue;if(t.body)++physical;if(!reason)++eligible;
            const float distance=Distance(p,f.hands[hand].pose);
            if(distance<nearest){nearest=distance;stats.nearestRef=ref;stats.nearestReason=reason;ObjectId(t.object,stats.nearestTypeId);std::memcpy(stats.nearestName,name,96);}
            if(!reason&&distance<=best){best=distance;found=t;pose=p;result=true;}
        }
        stats.physical=physical;stats.eligible=eligible;
        if(stats.nearestRef)stats.nearestMeters=std::sqrt(nearest)/f.scale;
        if(logFile){RuntimePaths::Print(logFile,"tick=%u hand=%d scanned=%u physical=%u eligible=%u nearest=%u type=%u name=%s distance=%.3f reason=%u chosen=%u\n",
            f.tick,hand,stats.scanned,physical,eligible,stats.nearestRef,stats.nearestTypeId,stats.nearestName,stats.nearestMeters,stats.nearestReason,result?found.ref:0);}
        return result;
    }
    bool Hold(const Token& t)override{Token current{};Pose pose{};char name[96]{};
        if(t.scene!=root||Describe(t.ref,current,pose,name)||current.object!=t.object||current.body!=t.body)return false;
        disable(reinterpret_cast<void*>(t.body));
        if(Identity(t))return true;
        // If the original exact component survived a failed disable, restore it.
        std::uintptr_t table=0,owner=0;
        if(t.scene==root&&resolve(t.ref)==t.object&&FindEvent(t.object,"QRigidBody")==t.body&&
           ReadAt(t.body,table)&&table==GameAddress::At(executable,0x381D24)&&ReadAt(t.body+0x24,owner)&&owner==t.object&&Particles(t.body))
            enable(reinterpret_cast<void*>(t.body));
        return false;
    }
    bool Read(const Token& t,Pose& p)override{return Identity(t)&&World(t.object,p);}
    bool Move(const Token& t,const Pose& p)override{if(!Good(p)||!Identity(t))return false;
        setRoot(reinterpret_cast<void*>(t.object),p.basis,p.position);return Identity(t);}
    bool Release(const Token& t,const Pose& p,const Pose& old,ThrowMotion::Vec speed,float dt)override{
        if(!Good(p)||!Good(old)||!Identity(t))return false;
        setRoot(reinterpret_cast<void*>(t.object),p.basis,p.position);
        setup(reinterpret_cast<void*>(t.body)); // Rebase existing particles from the object's new world pose.
        if(!Identity(t))return false;
        Velocity v{};std::memcpy(v.basis,p.basis,36);std::memcpy(v.oldBasis,old.basis,36);std::memcpy(v.position,p.position,12);
        if(refreshCarrier)refreshCarrier(reinterpret_cast<void*>(t.body));
        unsigned carrier=0;const auto& moving=ElevatorTransport::current;
        if(moving.previous.ref&&ReadAt(t.body+0xEC,carrier)&&carrier==moving.previous.ref)
            speed={speed.x-moving.velocity[0],speed.y-moving.velocity[1],speed.z-moving.velocity[2]};
        const float velocity[]{speed.x,speed.y,speed.z};for(int a=0;a<3;++a)v.oldPosition[a]=p.position[a]-velocity[a]*scale*dt;
        // Angular delta stays native, with a bound for pose discontinuities.
        float trace=0;for(int i=0;i<9;++i)trace+=p.basis[i]*old.basis[i];
        if(std::acos(std::clamp((trace-1)*.5f,-1.f,1.f))>20.f*dt)std::memcpy(v.oldBasis,p.basis,36);
        setVelocity(reinterpret_cast<void*>(t.body),&v);return resolve(t.ref)==t.object&&FindEvent(t.object,"QRigidBody")==t.body;
    }
} native;
}
bool Initialize(std::uintptr_t exe,const wchar_t* ini){
    if(executable)return executable==exe;executable=exe;
    for(const auto& signature:{std::pair<unsigned,const char*>{0xE5BE0,"a1c0a08b0085c07501cc8b442404"},
        {0xE5BC0,"a1c0a08b0085c07501cc51"},{0xE6FC0,"83ec08578bf98b"},
        {0xE69A0,"8b4904e998d1f4ff"},{0x1740A0,"51568bf18a86e8000000"},{0x1741A0,"51568bf18a86e8000000"},
        {0x1743F0,"81ec800000005355578bf98b4f246800007a44"},{0x174D30,"568bf1d946788b4e74"},{0x174340,"83ec28535556578b7c243c8bd98d4754"}}){
        if(!Prefix(signature.first,signature.second)){executable=0;return false;}}
    configured=GetPrivateProfileIntW(L"Interaction",L"PropGrab",0,ini)!=0;
    wchar_t text[256]{};GetPrivateProfileStringW(L"Interaction",L"PropGrabNames",L"bottle,cup,mug,glass,coffee,soda,chopping,cutting",text,256,ini);
    for(unsigned i=0;i<255;++i){allowed[i]=text[i]>=32&&text[i]<127?static_cast<char>(std::tolower(static_cast<unsigned char>(text[i]))):0;if(!text[i])break;}allowed[255]=0;
    wchar_t number[32]{};GetPrivateProfileStringW(L"Interaction",L"PropGrabRadiusMeters",L"0.35",number,32,ini);
    wchar_t* end=nullptr;const float value=std::wcstof(number,&end);if(end!=number&&!*end&&std::isfinite(value))radius=std::clamp(value,.05f,.85f);
    resolve=reinterpret_cast<ResolveFn>(GameAddress::At(exe,0xE5BE0));reference=reinterpret_cast<RefFn>(GameAddress::At(exe,0xE5BC0));find=reinterpret_cast<FindFn>(GameAddress::At(exe,0xE6FC0));
    disable=reinterpret_cast<BodyFn>(GameAddress::At(exe,0x1741A0));enable=reinterpret_cast<BodyFn>(GameAddress::At(exe,0x1740A0));setup=reinterpret_cast<BodyFn>(GameAddress::At(exe,0x174D30));
    refreshCarrier=reinterpret_cast<BodyFn>(GameAddress::At(exe,0x1743F0));
    setRoot=reinterpret_cast<PoseFn>(GameAddress::At(exe,0xE69A0));setVelocity=reinterpret_cast<VelocityFn>(GameAddress::At(exe,0x174340));
    if(configured&&ini)logFile=RuntimePaths::OpenLog(RuntimePaths::TraceFromFile(ini,L"prop-grab.log"));stats.installed=true;stats.enabled=configured;return true;
}
void Tick(const PropGrip::Frame& input){AcquireSRWLockExclusive(&lock);auto frame=input;
    frame.carrier=ElevatorTransport::current;
    frame.enabled=frame.enabled&&stats.installed&&configured;frame.radius=radius;
    if(executable){if((frame.enabled||engine.Snapshot().ownedMask)&&!native.Scene(frame.player))frame.gameplay=false;
        native.scale=frame.scale;engine.Tick(frame,native);stats.grip=engine.Snapshot();}
    const auto left=engine.HeldObject(0),right=engine.HeldObject(1);
    ReleaseSRWLockExclusive(&lock);
    static bool published=false;
    if(left||right||published){
        using Publish=void(__cdecl*)(std::uintptr_t,std::uintptr_t);
        static Publish publish=nullptr;
        if(!publish)if(const auto module=GetModuleHandleW(L"BloodMoneyReload.dll"))
            publish=reinterpret_cast<Publish>(GetProcAddress(module,"BloodMoneyReload_SyncWorldPropRenderObjects"));
        if(publish)publish(left,right);
        published=left||right;
    }
}
Stats Snapshot(){AcquireSRWLockShared(&lock);const auto result=stats;ReleaseSRWLockShared(&lock);return result;}
}
