#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "MinHook.h"
#include "hands_native_laser.hpp"
namespace {
using namespace HandsNativeLaser;
unsigned char* image=nullptr;Frame frame{};unsigned draws=0;float captured[4][6]{};unsigned capturedCount=0;
unsigned char player[8]{},weapons[2][8]{},geoms[3][64]{};
struct Effect {std::uintptr_t table;unsigned char rest[0x50];unsigned count;float ray[4][6];unsigned guard;};
static_assert(offsetof(Effect,count)==0x54&&offsetof(Effect,ray)==0x58,"native queue offsets");
void Check(bool value,const char* label){if(!value){std::fprintf(stderr,"FAIL %s\n",label);ExitProcess(1);}}
template<class T>void Put(void* p,unsigned offset,T value){std::memcpy(static_cast<unsigned char*>(p)+offset,&value,sizeof(value));}
template<class T>T Get(void* p,unsigned offset){T v{};std::memcpy(&v,static_cast<unsigned char*>(p)+offset,sizeof(v));return v;}
void Hex(unsigned rva,const char* text){auto nib=[](char c){return c<='9'?c-'0':c-'a'+10;};for(unsigned i=0;i<std::strlen(text)/2;++i)image[rva+i]=static_cast<unsigned char>(nib(text[2*i])*16+nib(text[2*i+1]));}
bool Reader(Frame& out){out=frame;return true;}
void __fastcall Flags(void* p,void*,unsigned set,unsigned clear){Put(p,0x3C,(Get<unsigned>(p,0x3C)|set)&~clear);}
bool __fastcall Render(void* p,void*,void* a,void* b){
    auto& effect=*static_cast<Effect*>(p);Check(a==reinterpret_cast<void*>(0x111)&&b==reinterpret_cast<void*>(0x222),"native render ABI/arguments unchanged");
    ++draws;capturedCount=effect.count;std::memcpy(captured,effect.ray,sizeof(captured));
    if(frame.configured&&effect.table==reinterpret_cast<std::uintptr_t>(image)+0x39CCF4){Check(!Get<unsigned char>(p,0x10)||!frame.mask,"left-only native hidden flag temporarily cleared");
        for(auto& g:geoms)Check(!(Get<unsigned>(g,0x3C)&2u),"player and both held guns excluded during native surface query");
        // Native display can restore player collision even if it started off.
        Put(geoms[0],0x3C,Get<unsigned>(geoms[0],0x3C)|2u);
    }
    effect.count=0;return false;
}
void Jump(unsigned at,void* fn){image[at]=0xB8;const auto p=reinterpret_cast<std::uintptr_t>(fn);std::memcpy(image+at+1,&p,4);image[at+5]=0xFF;image[at+6]=0xE0;}
}
int main(){
    image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));Check(image,"fixture image");
    Check(MH_Initialize()==MH_OK,"MinHook initialized");const auto base=reinterpret_cast<std::uintptr_t>(image);
    Check(!Install(base,Reader),"missing native signatures refused");
    // Exact queue machine code from supported EXE; not a reimplementation.
    Hex(0x251DC0,"8b014083f8047601cc8b018d14408d44d1048b542404568b3289308b72048970048b72088970088b720c89700c8b72108970108b52148950148b11428bc283f80489115e7601cc8b0148c20400");
    Hex(0x252220,"8b415483c15483ec1883f80473388b44241c8b108914248b50048b4008894424088b442420895424048b108954240c8b50048b4008895424108d14245289442418e85afbffff83c418c20800");
    Hex(0x252270,"81ece000000053578bf98b47145f5b81c4e0000000");Jump(0x252285,reinterpret_cast<void*>(&Render));
    Hex(0x33FC0,"8b542404");Jump(0x33FC4,reinterpret_cast<void*>(&Flags));
    FlushInstructionCache(GetCurrentProcess(),image,0x5C0000);
    Check(Install(base,Reader)&&Installed()&&Install(base,Reader),"verified/idempotent native effect hook install");
    using Draw=bool(__thiscall*)(void*,void*,void*);const auto draw=reinterpret_cast<Draw>(image+0x252270);
    Effect effect{};effect.table=base+0x39CCF4;effect.guard=0xBADC0FFE;
    frame.configured=true;frame.mask=3;frame.player=reinterpret_cast<std::uintptr_t>(player);
    Put(player,4,reinterpret_cast<std::uintptr_t>(geoms[0]));
    for(unsigned h=0;h<2;++h){frame.weapons[h]=reinterpret_cast<std::uintptr_t>(weapons[h]);Put(weapons[h],4,reinterpret_cast<std::uintptr_t>(geoms[h+1]));
        frame.start[h][0]=h?35.f:-35.f;frame.start[h][1]=140;frame.start[h][2]=20;
        std::memcpy(frame.end[h],frame.start[h],12);frame.end[h][2]+=10000;}
    auto resetFlags=[](){for(unsigned i=0;i<3;++i)Put(geoms[i],0x3C,i==0?0x100u:0x102u);};
    auto call=[&](){draw(&effect,reinterpret_cast<void*>(0x111),reinterpret_cast<void*>(0x222));Check(effect.guard==0xBADC0FFE,"native queue bounds");};
    resetFlags();effect.count=4;Put(&effect,0x10,static_cast<unsigned char>(1));call();
    Check(capturedCount==2&&!std::memcmp(captured[0],frame.start[0],12)&&!std::memcmp(captured[1],frame.start[1],12),"stock rays replaced with two independent current VR muzzles");
    Check(!std::memcmp(captured[0]+3,frame.end[0],12)&&!std::memcmp(captured[1]+3,frame.end[1],12),"two independent controller endpoints");
    Check(Get<unsigned char>(&effect,0x10)==1&&effect.count==0,"native visibility restored and display drains queue");
    for(unsigned i=0;i<3;++i)Check(Get<unsigned>(geoms[i],0x3C)==(i==0?0x100u:0x102u),"exact collision flags restored, including originally disabled body");
    resetFlags();call();Check(capturedCount==2&&effect.count==0,"second stereo render repopulates both rays after the first native drain");
    frame.mask=1;frame.start[0][0]=-77;resetFlags();call();Check(capturedCount==1&&captured[0][0]==-77,"left-only laser uses latest muzzle");
    frame.mask=2;resetFlags();call();Check(capturedCount==1&&captured[0][0]==35,"right-only uses same native effect path");
    frame.mask=0;resetFlags();effect.count=2;call();Check(!capturedCount,"tracking/menu/weapon authorization loss clears native laser queue");
    frame.mask=3;frame.start[0][0]=NAN;resetFlags();call();Check(capturedCount==1&&captured[0][0]==35,"invalid individual ray rejected without losing other hand");
    frame.configured=false;effect.count=1;effect.ray[0][0]=123;call();Check(capturedCount==1&&captured[0][0]==123,"disabled VR preserves stock laser");
    frame.configured=true;effect.table=base+0x39CCF0;effect.count=1;call();Check(capturedCount==1,"unrelated effect is not hijacked");
    effect.table=base+0x39CCF4;effect.count=5;const auto beforeCorrupt=draws;call();
    Check(draws==beforeCorrupt,"malformed native queue is rejected before display");
    const auto stats=Snapshot();Check(draws==8&&stats.draws==6&&stats.rays[0]==3&&stats.rays[1]==4&&stats.rejected==1,"native per-hand submission counters");
    Check(MH_DisableHook(MH_ALL_HOOKS)==MH_OK&&MH_Uninitialize()==MH_OK,"hook cleanup");VirtualFree(image,0,MEM_RELEASE);
    std::puts("PASS native VR laser: real queue code, native render ABI, both/left/right hands, fresh muzzles, stock replacement, visibility/collision restoration, invalid rays, disabled VR and unrelated effects.");
}
