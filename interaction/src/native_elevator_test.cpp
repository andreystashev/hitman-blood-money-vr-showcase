#include "native_elevator.cpp"
#include <cassert>
#include <cstdio>
namespace BodyGrab {bool held=false;bool IsBodyHeld(std::uintptr_t,unsigned,unsigned){return held;}}
using namespace NativeElevator;
namespace {
unsigned char data[0xA50]{},hero[0x1400]{},actor[0xC00]{},geometry[0x60]{},car[0x60]{},carGeometry[0x60]{},modifier[0x310]{},ragdoll[0x240]{},nav[0x40]{},systemData[0xC0]{},engine[0xC0]{};
unsigned navMoves=0,rootMoves=0;bool alive=true,changeScene=false;float nativeY=0;
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
template<class T>void Put(void* p,unsigned off,const T& v){std::memcpy(static_cast<unsigned char*>(p)+off,&v,sizeof(v));}
void Jump(unsigned rva,void* fn){unsigned char code[]{0xE9,0,0,0,0};const unsigned delta=unsigned(Ptr(fn)-(exe+rva)-5);std::memcpy(code+1,&delta,4);std::memcpy(reinterpret_cast<void*>(exe+rva),code,5);}
std::uintptr_t __cdecl ResolveObject(unsigned ref){return ref==11&&alive?Ptr(actor):ref==90?Ptr(car):0;}
unsigned __thiscall Reference(void* object){assert(object==actor);return 11;}
void __thiscall Original(void* object){assert(object==actor);Put(geometry,0x28,nativeY);if(changeScene)Put(engine,0x90,exe+0x200);}
void __thiscall MoveNav(void* object,const float*){assert(object==nav);++navMoves;}
void __thiscall RootPose(void* object,float* basis,float* position){assert(object==actor);std::memcpy(basis,geometry,36);std::memcpy(position,geometry+0x24,12);}
void __thiscall MoveRoot(void* object,const float* basis,const float* position){assert(object==actor);std::memcpy(geometry,basis,36);std::memcpy(geometry+0x24,position,12);++rootMoves;}
void Lift(float y){Put(carGeometry,0x28,y);}
float Height(){float y=0;std::memcpy(&y,geometry+0x28,4);return y;}
}
int main(){
    exe=Ptr(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(exe);
    const float basis[]{0,0,1,0,1,0,1,0,0},extents[]{180,150,180};
    Put(reinterpret_cast<void*>(exe),0x4BA0C0,Ptr(data));Put(reinterpret_cast<void*>(exe),0x42083C,Ptr(data));Put(data,0xA40,Ptr(hero));
    Put(reinterpret_cast<void*>(exe),0x420820,Ptr(systemData));Put(systemData,0xB8,Ptr(engine));Put(engine,0x90,exe+0x100);
    Put(actor,0,exe+0x396334);Put(reinterpret_cast<void*>(exe),0x396490,exe+0x23E1C0);Put(actor,4,Ptr(geometry));Put(geometry,0,basis);
    Put(actor,0x84,Ptr(modifier));Put(modifier,0x308,Ptr(ragdoll));Put(actor,0x5E2,static_cast<unsigned char>(1));Put(actor,0x928,100.f);
    Put(car,4,Ptr(carGeometry));Put(carGeometry,0,basis);Put(carGeometry,0x40,extents);Put(actor,0xB40,90u);
    Put(actor,0x3F4,Ptr(nav));Put(nav,0,exe+0x390000);Put(reinterpret_cast<void*>(exe),0x39001C,exe+0x186AD0);
    Jump(0xE5BE0,reinterpret_cast<void*>(&ResolveObject));Jump(0xE5BC0,reinterpret_cast<void*>(&Reference));Jump(0x186AD0,reinterpret_cast<void*>(&MoveNav));
    Jump(0xE6990,reinterpret_cast<void*>(&RootPose));Jump(0xE69A0,reinterpret_cast<void*>(&MoveRoot));
    UpdateActor(actor,Original);assert(!rootMoves&&observed==1); // Standing actors remain entirely native.
    Put(ragdoll,0x21B,static_cast<unsigned char>(1));Lift(5);nativeY=5;UpdateActor(actor,Original);assert(!rootMoves);
    Put(ragdoll,0x21B,static_cast<unsigned char>(0));Put(actor,0xB40,0u);Lift(10);nativeY=0;UpdateActor(actor,Original);
    assert(rootMoves==1&&navMoves==1&&Height()==10&&recoveries==1); // Lost native membership during recovery keeps its exact lift.
    for(float y:{20.f,30.f,10.f,-5.f}){Lift(y);UpdateActor(actor,Original);assert(Height()==y);}
    const auto moves=rootMoves;nativeY=-5;UpdateActor(actor,Original);assert(rootMoves==moves); // Already-correct native following is not doubled.
    BodyGrab::held=true;Lift(15);nativeY=0;UpdateActor(actor,Original);assert(rootMoves==moves);BodyGrab::held=false;
    Put(actor,0xB40,90u);nativeY=15;UpdateActor(actor,Original);Put(ragdoll,0x21B,static_cast<unsigned char>(1));UpdateActor(actor,Original);
    Put(ragdoll,0x21B,static_cast<unsigned char>(0));changeScene=true;nativeY=0;UpdateActor(actor,Original);assert(rootMoves==moves);
    changeScene=false;Put(engine,0x90,exe+0x100);Put(actor,0x5E2,static_cast<unsigned char>(0));UpdateActor(actor,Original);assert(rootMoves==moves);
    VirtualFree(reinterpret_cast<void*>(exe),0,MEM_RELEASE);
    std::puts("NPC elevator recovery: standing/physics remain native, retained exact lift, up/down floor following, nav+mesh agreement, grip reservation, death and scene guards PASS");
}
