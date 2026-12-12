#include "prop_grab.cpp"
#include <cassert>
using namespace PropGrab;
namespace {
template<class T> void Put(void* p,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(p)+off,&value,sizeof(value));}
unsigned char object[0x110]{},baseGeom[0x70]{},body[0xF4]{},particles[5*0x34]{};
bool alive=true,hasBody=true;unsigned disabled=0,enabled=0,rebased=0,moved=0;Velocity released{};
unsigned nextCarrier=0,refreshes=0;
std::uintptr_t __cdecl Resolve(std::uint32_t ref){return ref==71&&alive?reinterpret_cast<std::uintptr_t>(object):0;}
std::uintptr_t __attribute__((thiscall)) Find(void* o,const char* name){assert(o==object);return hasBody&&!std::strcmp(name,"QRigidBody")?reinterpret_cast<std::uintptr_t>(body):0;}
void __attribute__((thiscall)) Disable(void* b){assert(b==body);body[0xE8]&=~2u;++disabled;}
void __attribute__((thiscall)) Enable(void* b){assert(b==body);body[0xE8]|=2u;++enabled;}
void __attribute__((thiscall)) Setup(void* b){assert(b==body);++rebased;}
void __attribute__((thiscall)) Refresh(void* b){assert(b==body);++refreshes;Put(body,0xEC,nextCarrier);}
void __attribute__((thiscall)) Set(void* o,const float* r,const float* p){assert(o==object);std::memcpy(baseGeom,r,36);std::memcpy(baseGeom+0x24,p,12);++moved;}
void __attribute__((thiscall)) VelocitySet(void* b,const Velocity* v){released=*v;Enable(b);}
}
int main(){
    auto* exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(exe);
    executable=reinterpret_cast<std::uintptr_t>(exe);const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
    Put(object,0,executable+0x380000);Put(object,4,ptr(baseGeom));
    Put(exe,0x380000+0x100,executable+0xE6FC0);Put(exe,0x380000+0x9C,executable+0xE69A0);Put(exe,0x380000+0x34,executable+0x110000);
    exe[0x110000]=0xB8;Put(exe,0x110001,111u);exe[0x110005]=0xC3;
    for(unsigned rva:{0x59BF50u,0x57BD60u,0x572984u}){Put(exe,rva,rva);Put(exe,rva+4,0xffffffffu);}
    Put(exe,0x4BA0C0,std::uintptr_t(1));Put(body,0,executable+0x381D24);Put(body,0x24,ptr(object));body[0xE8]=3;
    Put(body,0x38,ptr(particles));
    const Pose start{};Put(baseGeom,0,start.basis);Put(baseGeom,0x24,start.position);
    const char name[]="bottle_table_01";Put(baseGeom,0x6C,ptr(const_cast<char*>(name)));Put(baseGeom,0x50,std::uintptr_t(0));
    resolve=Resolve;find=Find;disable=Disable;enable=Enable;setup=Setup;setRoot=Set;setVelocity=VelocitySet;
    native.root=123;Token t{};Pose p{};char n[96]{};
    assert(!native.Describe(71,t,p,n)&&!std::strcmp(n,name));
    Put(body,0x38,std::uintptr_t(0));assert(native.Describe(71,t,p,n)==4&&!native.Hold(t)&&disabled==0);
    Put(body,0x38,std::uintptr_t(1));assert(native.Describe(71,t,p,n)==4);
    Put(body,0x38,ptr(particles));Put(particles,4*0x34+0xC,std::numeric_limits<float>::infinity());assert(native.Describe(71,t,p,n)==4);
    Put(particles,4*0x34+0xC,0.f);assert(!native.Describe(71,t,p,n));
    assert(native.Hold(t)&&disabled==1&&body[0xE8]==1&&native.Read(t,p));
    p.position[0]=50;assert(native.Move(t,p)&&moved==1);const auto old=p;
    assert(native.Release(t,p,old,{2,0,0},.01f)&&rebased==1&&enabled==1&&body[0xE8]==3);
    assert(released.position[0]==50&&released.oldPosition[0]==48);
    float packet[24]{};std::memcpy(packet,&released,sizeof(packet));assert(packet[18]==48&&packet[21]==50); // Retail ABI: previous before current.
    assert(native.Hold(t));alive=false;assert(!native.Move(t,p)&&!native.Release(t,p,old,{},.01f)&&enabled==1);alive=true;
    body[0xE8]=3;assert(native.Hold(t));body[0xE8]=3;assert(!native.Release(t,p,old,{},.01f)&&enabled==1); // Foreign reactivation.
    hasBody=false;assert(native.Describe(71,t,p,n)==1);hasBody=true;
    const char door[]="glass_door";Put(baseGeom,0x6C,ptr(const_cast<char*>(door)));assert(native.Describe(71,t,p,n)==3);
    Put(baseGeom,0x6C,ptr(const_cast<char*>(name)));Put(exe,0x110001,0x59BF50u);assert(native.Describe(71,t,p,n)==2);Put(exe,0x110001,111u);
    Put(baseGeom,0x50,ptr(baseGeom));assert(!World(ptr(object),p));Put(baseGeom,0x50,std::uintptr_t(0));
    native.scannedRoot=native.root;native.scannedAt=100;native.refs={71};Frame f;f.scale=100;f.radius=.85f;f.tick=100;
    assert(native.Find(f,0,t,p)&&stats.eligible==1&&stats.nearestRef==71);
    native.root=999;assert(!native.Hold(t));
    native.root=123;refreshCarrier=Refresh;
    for(float direction:{-1.f,1.f})for(bool attached:{false,true}){
        auto& carrier=ElevatorTransport::current;carrier.Update({7,0x1234,{0,0,0}},1,100);carrier.velocity[1]=direction;
        nextCarrier=attached?7:0;Put(body,0xEC,attached?0u:7u);const auto before=refreshes;
        assert(native.Hold(t)&&native.Release(t,p,p,{2,2+direction,0},.01f)&&refreshes==before+1);
        const float expected=(2+(attached?0:direction))*100*.01f;
        assert(std::fabs(released.position[1]-released.oldPosition[1]-expected)<.0001f);
    }
    ElevatorTransport::current.Reset();
    VirtualFree(exe,0,MEM_RELEASE);executable=0;
    std::puts("Native scene props: exact REF/component lease, physical pause/rebase/release, native velocity ABI, excluded types and parent cycles PASS");
}
