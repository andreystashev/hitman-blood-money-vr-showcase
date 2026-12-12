#include "npc_loot.cpp"
#include <cassert>
namespace {
using namespace NpcLoot;
unsigned char actorMem[0xB60]{},actorTable[0x704]{},itemMem[3][0x140]{},itemTable[0x300]{};
unsigned char templateMem[0x200]{},templateTable[0x300]{},inv[0x140]{},invTable[0xB0]{},blockMem[0x40]{};
unsigned char dataMem[0xB00]{},sysMem[0xC0]{},engineMem[0xA0]{},worldMem[0x60]{},geomMem[0x60]{};
unsigned char extraActors[64][0xB60]{};
std::uintptr_t image=0;unsigned drops=0,removes=0,changes=0;bool permit=true,foreign=false,changeScene=false;
template<class T>void Put(void* p,unsigned off,T value){std::memcpy(static_cast<unsigned char*>(p)+off,&value,sizeof(value));}
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
void Pointer(void* p,unsigned off,void* value){Put(p,off,Ptr(value));}
std::uintptr_t __cdecl Resolve(unsigned ref){if(ref==11)return Ptr(actorMem);if(ref==20)return Ptr(templateMem);if(ref>=1&&ref<=3)return Ptr(itemMem[ref-1]);if(ref>=100&&ref<164)return Ptr(extraActors[ref-100]);return 0;}
unsigned __attribute__((thiscall)) Reference(void* p){if(p==actorMem)return 11;for(unsigned i=0;i<64;++i)if(p==extraActors[i])return 100+i;return 0;}
std::uintptr_t __attribute__((thiscall)) Find(void* p,const char* name){assert(!std::strcmp(name,"Inventory"));return p==actorMem?Ptr(inv):0;}
std::uintptr_t __attribute__((thiscall)) Pickup(void*){return permit;}
bool __attribute__((thiscall)) State(void* p,int state,void*){Put(p,0x4C,state);++changes;return true;}
void __attribute__((thiscall)) Owner(void* p,unsigned ref,void* world,bool notify,bool enabled){
    if(changeScene)Put(dataMem,0xA40,std::uintptr_t(0));
    assert(!ref&&world==worldMem&&notify&&enabled);unsigned old=0;Read(Ptr(p)+0x58,old);assert(old==11);
    Put(p,0x58,foreign?99u:0u);++removes;
    unsigned refs[256]{},count=0;assert(Items(Ptr(inv),refs,count));
    unsigned n=0;for(unsigned i=0;i<count;++i)if(Resolve(refs[i])!=Ptr(p))Put(blockMem,0x10+4*n++,refs[i]);
    Put(blockMem,8,n);Put(inv,0x64,n);if(!n){Put(inv,0x54,std::uintptr_t(0));Put(inv,0x58,std::uintptr_t(0));}
}
void __attribute__((thiscall)) Root(void*,const float*,const float* p){for(unsigned a=0;a<3;++a)assert(std::isfinite(p[a]));}
void __attribute__((thiscall)) Drop(void* who,void* item,bool rigid,bool silent){unsigned owner=1,state=0;assert(who==actorMem&&rigid&&!silent);Read(Ptr(item)+0x58,owner);Read(Ptr(item)+0x4C,state);assert(!owner&&state==1);++drops;}
void Jump(unsigned offset,void* fn){const unsigned char op[]{0xB8,0,0,0,0,0xFF,0xE0};std::memcpy(reinterpret_cast<void*>(image+offset),op,7);Put(reinterpret_cast<void*>(image),offset+1,Ptr(fn));}
void Hex(unsigned off,const char* hex){auto d=[](char c){return c<='9'?c-'0':c-'a'+10;};for(unsigned i=0;hex[2*i];++i)*reinterpret_cast<unsigned char*>(image+off+i)=static_cast<unsigned char>((d(hex[i*2])<<4)|d(hex[i*2+1]));}
void Reset(){
    drops=removes=changes=0;permit=true;foreign=false;changeScene=false;for(auto& p:pending)p={};nextScan=0;scanCursor=0;
    std::memset(actorMem,0,sizeof(actorMem));std::memset(inv,0,sizeof(inv));
    Pointer(actorMem,0,actorTable);Pointer(actorMem,4,geomMem);
    Put(actorTable,0x560,image+0x104A30);Put(actorTable,0x6AC,image+0x232330);Put(actorTable,0x4B4,image+0x11E7A0);
    Put(actorMem,0x5E2,static_cast<unsigned char>(2));Put(actorMem,0xA3C,static_cast<unsigned char>(0x10));
    const float basis[9]{0,0,1,0,1,0,1,0,0};std::memcpy(geomMem,basis,sizeof(basis));
    Pointer(inv,0,invTable);Put(invTable,0xA0,image+0x1C5880);Pointer(inv,0x24,actorMem);
    Pointer(inv,0x54,blockMem);Pointer(inv,0x58,blockMem);Put(inv,0x5C,8);Put(inv,0x60,8);Put(inv,0x64,2);Put(inv,0x68,1);
    Put(blockMem,4,std::uintptr_t(0));Put(blockMem,8,2);Put(blockMem,0x10,1u);Put(blockMem,0x14,2u);
    Pointer(templateMem,0,templateTable);Put(templateTable,0x27C,image+0x2000);
    for(auto& item:itemMem){std::memset(item,0,sizeof(item));Pointer(item,0,itemTable);Pointer(item,4,geomMem);Put(item,0x58,11u);Put(item,0x4C,1);Put(item,0x50,20u);}
    Put(itemTable,0x250,image+0x111210);Put(itemTable,0x25C,image+0x114000);Put(itemTable,0x27C,image+0x1113E0);
    Put(actorMem,0x908,3u); // Personal weapon is outside the ordinary loot list.
    Pointer(dataMem,0xA40,worldMem);Put(dataMem,8,1u);Pointer(dataMem,0xC,actorMem);
    Pointer(reinterpret_cast<void*>(image),0x42083C,dataMem);Pointer(reinterpret_cast<void*>(image),0x420820,sysMem);
    Pointer(sysMem,0xB8,engineMem);Pointer(engineMem,0x90,worldMem);
    executable=image;enabled=true;scale=100;hero=Ptr(worldMem);scene=Ptr(worldMem);generation=1;
    resolve=Resolve;reference=Reference;find=Find;root=Root;drop=Drop;
}
}
int main(){
    image=Ptr(VirtualAlloc(nullptr,0x5C0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(image);
    Hex(0xE6FC0,"83ec08578bf9");Hex(0x1113E0,"83ec08538b5c2410568bf1");Hex(0x11E7A0,"b870c90000");Hex(0x1C5780,"83ec0c538b5c2414");
    assert(NpcLoot::Initialize(image,L"missing-npc-test.ini",100));
    *reinterpret_cast<unsigned char*>(image+0x1113E0)=0;assert(!NpcLoot::Initialize(image,L"missing-npc-test.ini",100));
    Jump(0x1113E0,reinterpret_cast<void*>(Owner));Jump(0x114000,reinterpret_cast<void*>(State));Jump(0x2000,reinterpret_cast<void*>(Pickup));
    // Live dead guard: state1, NPC owner, inventory entry and empty hands.
    // NPC inventory uses state1 even though player-stored weapons use state2.
    Reset();unsigned refs[256]{},count=0;assert(Items(Ptr(inv),refs,count)&&count==2);
    Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(drops==3&&removes==3); // Two loot items and personal gun.
    Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(drops==3); // Original objects now belong to world, no duplication.
    Reset();for(auto& item:itemMem)Put(item,0x4C,2);Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(drops==3); // State2 remains supported.
    Reset();Put(actorMem,0x5E2,static_cast<unsigned char>(1));Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(!drops&&!changes);
    Reset();Put(actorMem,0xA3D,static_cast<unsigned char>(0x20));Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(!drops);
    Reset();Put(actorMem,0x328,1u);Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(drops==2); // Native hand animation retains its item.
    Reset();Put(itemMem[0],0x58,99u);Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(drops==2);
    Reset();permit=false;Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(!drops&&!changes);
    Reset();Put(inv,0x64,257);Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(!drops&&!changes);
    Reset();foreign=true;Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(!drops); // Callback transferred ownership: no stealing.
    Reset();changeScene=true;Spill(Ptr(dataMem),Ptr(actorMem),11,Ptr(worldMem));assert(!drops&&removes==1); // Native callback invalidated the scene.
    Reset();InteractionGame::Context context{};context.player=hero;context.generation=1;context.gameplay=context.supported=true;context.busy=false;
    Tick(context,false);assert(!pending[0].ref);Tick(context,true);assert(pending[0].ref==11&&!drops);
    pending[0].since=GetTickCount()-1000;nextScan=0;context.busy=true;Tick(context,true);assert(!drops);
    context.busy=false;Tick(context,true);assert(drops==3);
    Reset();context.generation=2;Tick(context,true);assert(!drops&&pending[0].ref==11); // Load/new generation restarts settling delay.
    Put(actorMem,0x5E2,static_cast<unsigned char>(1));nextScan=0;Tick(context,true);assert(!pending[0].ref); // Revival.
    Put(actorMem,0x5E2,static_cast<unsigned char>(0));nextScan=0;Tick(context,true);assert(pending[0].ref==11&&!drops);
    pending[0].since=GetTickCount()-1000;nextScan=0;Tick(context,true);assert(drops==3); // Newly acquired loot can drop after another knockout.
    // Dense rooms are processed in small game-thread slices. Most corpses
    // are already empty; they must not repeatedly snapshot items or move roots.
    Reset();context.generation=1;
    for(unsigned i=0;i<64;++i){std::memcpy(extraActors[i],actorMem,sizeof(actorMem));
        Put(extraActors[i],0x908,0u);Pointer(dataMem,0xC+i*4,extraActors[i]);}
    Pointer(dataMem,0xC+64*4,actorMem);Put(dataMem,8,65u);
    const auto beforeDense=Snapshot();
    for(unsigned i=0;i<5;++i){nextScan=0;Tick(context,true);assert(Snapshot().lastActors<=16&&Snapshot().lastSpills<=1);}
    assert(pending[64].ref==11&&!drops);
    for(auto& p:pending)if(p.ref)p.since=GetTickCount()-1000;
    for(unsigned i=0;i<5;++i){nextScan=0;Tick(context,true);assert(Snapshot().lastActors<=16&&Snapshot().lastSpills<=1);}
    assert(drops==3&&Snapshot().spills-beforeDense.spills==1&&Snapshot().emptySkips>beforeDense.emptySkips);
    for(auto& p:pending)p.probeAt=0;
    for(unsigned i=0;i<5;++i){nextScan=0;Tick(context,true);}
    assert(drops==3&&Snapshot().spills-beforeDense.spills==1); // Empty original objects do no full Spill work.
    // New script-provided inventory on the same corpse is discovered again;
    // neither a raw-pointer once flag nor the old empty result suppresses it.
    Pointer(inv,0x54,blockMem);Pointer(inv,0x58,blockMem);Put(inv,0x64,1);Put(blockMem,8,1);Put(blockMem,0x10,1u);
    Put(itemMem[0],0x58,11u);pending[64].probeAt=0;
    for(unsigned i=0;i<5;++i){nextScan=0;Tick(context,true);}
    assert(drops==4&&Snapshot().spills-beforeDense.spills==2);
    // A load restarts identity/settling even when pointers and actor REF match.
    ++context.generation;nextScan=0;Tick(context,true);
    assert(!pending[64].ref&&!Snapshot().lastSpills);
    VirtualFree(reinterpret_cast<void*>(image),0,MEM_RELEASE);std::puts("NPC loot: PASS");
}
