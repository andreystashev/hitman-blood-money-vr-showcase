#include "world_billboard_native.cpp"
#include <cassert>
#include <cstdio>
using namespace WorldBillboardNative;
namespace {
unsigned char geometry[0x100]{},instance[0x40]{},context[0x200]{},resource[0x40]{},primitive[0x40]{},material[0x60]{};
char materialName[96]="Plants/M05/Billboard_Palm_M05_01a";
bool active=true;unsigned prepared=0,drawn=0;
const float native[12]={0,0,1,-.6f,.8f,0,.8f,.6f,0,120,466,-500};
template<class T> void Put(void* p,unsigned offset,const T& v){std::memcpy(static_cast<unsigned char*>(p)+offset,&v,sizeof(v));}
std::uint32_t Ptr(void* p){return reinterpret_cast<std::uint32_t>(p);}
void __thiscall PrepareFixture(void* g,void* ctx,void* obj){
    assert(g==geometry&&ctx==context&&obj==instance);++prepared;
    Put(ctx,0x2c,native);Put(ctx,0x178,std::uint32_t(123));
}
bool View(const float inverse[12],float output[3]){
    assert(inverse[0]==42);assert(prepared>0);const float eye[3]{120,170,-600};std::memcpy(output,eye,sizeof(eye));return active;
}
void __cdecl SceneDraw(void* g,void* ctx){
    assert(g==geometry&&ctx==context&&prepared==drawn+1);
    std::uint32_t nativeTag=0;
    assert(Read(Ptr(ctx)+0x178,nativeTag)&&nativeTag==123);
    ++drawn;
}
}
int main(){
    auto* exe=VirtualAlloc(nullptr,0x500000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);assert(exe);executable=Ptr(exe);
    Put(instance,4,Ptr(resource));Put(resource,8,Ptr(primitive)|0x80000000u);
    Put(primitive,2,std::uint16_t(8));Put(primitive,4,std::uint32_t(0));Put(primitive,0xd,std::uint8_t(3));
    Put(resource,4,Ptr(material));Put(material,4,Ptr(materialName));
    Put(context,0x5c,42.f);original=PrepareFixture;viewReader=View;
    assert(!SetDraw(SceneDraw));drawReady=true;
    assert(SetDraw(SceneDraw)&&SetDraw(SceneDraw));
    assert(!SetDraw(+[](void*,void*){}));
    // Invoke with the engine's thiscall ABI: ECX=geometry, two stack arguments.
    auto* entry=static_cast<unsigned char*>(exe)+0x77ab0;entry[0]=0xe9;
    const auto relative=Ptr(reinterpret_cast<void*>(&Hook))-Ptr(entry)-5;Put(entry,1,relative);
    DWORD protection=0;assert(VirtualProtect(entry,5,PAGE_EXECUTE_READ,&protection));
    FlushInstructionCache(GetCurrentProcess(),entry,5);
    const auto detour=reinterpret_cast<Prepare>(entry);detour(geometry,context,instance);
    float model[12]{};assert(Read(Ptr(context)+0x2c,model));
    assert(model[0]==0&&model[2]==1&&model[3]==0&&model[4]==1&&model[5]==0&&model[6]==1&&model[7]==0);
    assert(!std::memcmp(model+9,native+9,3*sizeof(float)));
    std::uint32_t tag=0;assert(Read(Ptr(context)+0x178,tag)&&tag==123);
    active=false;detour(geometry,context,instance);assert(Read(Ptr(context)+0x2c,model));
    assert(!std::memcmp(model,native,sizeof(model))); // Other camera/menu: original output.
    active=true;Put(primitive,0xd,std::uint8_t(2));detour(geometry,context,instance);
    assert(Read(Ptr(context)+0x2c,model)&&model[3]==0&&model[4]==1&&model[5]==0); // Camera-axis billboard also stays world upright.
    assert(!std::memcmp(model+9,native+9,3*sizeof(float)));
    Put(primitive,0xd,std::uint8_t(0));detour(geometry,context,instance);
    assert(Read(Ptr(context)+0x2c,model)&&!std::memcmp(model,native,sizeof(model))); // Authored non-billboard transform.
    Put(primitive,0xd,std::uint8_t(3));std::strcpy(materialName,"Effects/Glow/Glow_10_FX");
    detour(geometry,context,instance);assert(Read(Ptr(context)+0x2c,model)&&!std::memcmp(model,native,sizeof(model)));
    const auto stats=Snapshot();assert(drawn==5&&prepared==5&&stats.seen==5&&stats.recognized==3&&stats.corrected==2&&stats.viewRejected==1&&!stats.failed);
    VirtualFree(exe,0,MEM_RELEASE);
    std::puts("Native billboard thiscall ABI, post-Prepare transform, original centre/state, auxiliary camera and material isolation: PASS");
}
