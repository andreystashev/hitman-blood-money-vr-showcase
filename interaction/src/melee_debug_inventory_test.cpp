#include "melee_debug_inventory.cpp"
#include <cassert>
namespace {
template<class T>void Put(void* p,unsigned offset,const T& v){std::memcpy(static_cast<char*>(p)+offset,&v,sizeof(v));}
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
char hero[0x1100]{},heroTable[0x110]{},root[8]{},data[0xB00]{},sys[0xC0]{},engine[0xC0]{};
char inv[0x70]{},block[0x100]{},top[0x10]{},pool[0x20]{},entries[0x70*4]{};
char templates[3][0x170]{},items[8][0x160]{},sourceGun[0x160]{},ammoTemplate[0x74]{},ground[0x70]{},locator[0x70]{},primitive[0x44]{};
unsigned allocated=0,ownedCount=0,invRefs[8]{},gives=0,destroyed=0;
bool deleted[8]{},failCreate=false,failState=false,failAdd=false,partialAdd=false;
bool missingModel=false;
std::uintptr_t __cdecl Lookup(unsigned ref){
    if(ref==1)return Ptr(hero);if(ref>=10&&ref<13)return Ptr(templates[ref-10]);
    if(ref==4)return Ptr(sourceGun);if(ref==5)return Ptr(ammoTemplate);
    if(ref>=20&&ref<20+allocated&&!deleted[ref-20])return Ptr(items[ref-20]);return 0;
}
unsigned __attribute__((thiscall)) Reference(void* p){
    if(p==sourceGun)return 4;
    for(unsigned i=0;i<3;++i)if(p==templates[i])return 10+i;
    for(unsigned i=0;i<allocated;++i)if(p==items[i]&&!deleted[i])return 20+i;
    return 0;
}
void* __attribute__((thiscall)) Find(void* p,const char* name){assert(p==hero&&std::strcmp(name,"Inventory")==0);return inv;}
void Sync(){Put(inv,0x54,Ptr(block));Put(inv,0x58,Ptr(block));Put(inv,0x5C,16);Put(inv,0x60,16);Put(inv,0x64,int(ownedCount));Put(inv,0x68,1);
    Put(block,8,int(ownedCount));for(unsigned i=0;i<ownedCount;++i)Put(block,0x10+i*4,invRefs[i]);}
std::uintptr_t __attribute__((thiscall)) Create(void* p,void* parent,unsigned cls,bool a,bool b){
    assert(parent==root&&cls==0x4954454D&&!a&&!b);if(failCreate)return 0;
    const auto templ=Reference(p);assert(templ&&allocated<8);const auto object=Ptr(items[allocated++]);
    Put(reinterpret_cast<void*>(object),0,MeleeDebugInventory::executable+0x3985CC);
    Put(reinterpret_cast<void*>(object),0x50,templ);
    if(!missingModel)Put(reinterpret_cast<void*>(object),0x124,Ptr(ground));
    if(templ==12)Put(reinterpret_cast<void*>(object),0x90,5u);
    return object;
}
void __attribute__((thiscall)) Count(void* p,int count){assert(Reference(p)>=20&&count==1);Put(p,0x94,count);}
bool __attribute__((thiscall)) State(void* p,int state,void* aux){assert(Reference(p)>=20&&state==2&&!aux);
    if(failState)return false;Put(p,0x4C,state);return true;}
void* __attribute__((thiscall)) Add(void* p,unsigned ref){assert(p==inv&&ref>=20);const auto object=Lookup(ref);assert(object);
    if(failAdd)return nullptr;
    Put(reinterpret_cast<void*>(object),0x58,1u);invRefs[ownedCount++]=ref;Sync();++gives;
    return partialAdd?nullptr:reinterpret_cast<void*>(object);
}
void __attribute__((thiscall)) Destroy(void* p){const auto ref=Reference(p);unsigned owner=99;assert(ref>=20);
    MeleeDebugInventory::Read(Ptr(p)+0x58,owner);assert(!owner);deleted[ref-20]=true;++destroyed;}
}
int main(){using namespace MeleeDebugInventory;
    // Missing settings must not silently enable developer item grants.
    wchar_t folder[MAX_PATH]{},ini[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,folder)&&GetTempFileNameW(folder,L"vrc",0,ini));
    Initialize(0,ini);assert(!Snapshot().enabled);
    assert(WritePrivateProfileStringW(L"Interaction",L"DebugMeleeInventory",L"1",ini));
    Initialize(0,ini);assert(Snapshot().enabled);
    assert(WritePrivateProfileStringW(L"Interaction",L"DebugMeleeInventory",L"0",ini));
    Initialize(0,ini);assert(!Snapshot().enabled);
    assert(WritePrivateProfileStringW(L"Interaction",L"DebugFirearmInventory",L"1",ini));
    Initialize(0,ini);assert(Snapshot().enabled&&Wanted(0x12)&&!Wanted(0x26));DeleteFileW(ini);
    grantFirearms=false;grantMelee=true;
    auto* exe=static_cast<char*>(VirtualAlloc(nullptr,0x500000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(exe);
    executable=Ptr(exe);resolve=Lookup;reference=Reference;find=Find;create=Create;setState=State;add=Add;destroy=Destroy;setCount=Count;
    Put(exe,0x42083C,Ptr(data));Put(data,0xA40,Ptr(hero));Put(exe,0x420820,Ptr(sys));Put(sys,0xB8,Ptr(engine));Put(engine,0x90,Ptr(root));
    Put(hero,0,Ptr(heroTable));Put(heroTable,0x100,executable+0xE6FC0);Put(inv,0x24,Ptr(hero));
    Put(exe,0x4BA0C0,Ptr(top));Put(top,0xC,Ptr(pool));Put(pool,4,0x70u);Put(pool,8,4u);Put(pool,0xC,Ptr(entries));
    Put(ground,4,Ptr(locator));Put(locator,0x68,1u);Put(exe,0x4C3E0C,Ptr(primitive));Put(primitive,2,std::uint16_t(1));
    const int types[]{0x2A,0xC9,0x12};
    for(unsigned i=0;i<3;++i){Put(templates[i],0,executable+0x399F54);Put(templates[i],0x160,types[i]);Put(entries,i*0x70+0x60,Ptr(templates[i]));}
    Put(entries,3*0x70+0x60,Ptr(templates[0]));
    assert(Wanted(0x13F)&&Wanted(0x26)&&!Wanted(0x12));assert(Collect()&&total==2);
    player=Ptr(hero);playerRef=1;scene=Ptr(root);Put(inv,0x5C,16);Put(inv,0x60,16);Put(inv,0x68,1);
    bool owned=true;assert(Owned(0x2A,owned)&&!owned);
    InteractionGame::Context context{};context.player=Ptr(hero);context.playerRef=1;context.gameplay=context.supported=true;context.busy=false;
    context.gameThread=GetCurrentThreadId();current.enabled=current.ready=true;issued=true;
    Tick(context);Tick(context);assert(gives==2&&current.given==2&&Snapshot().pending==0&&current.lastFailure==0);
    assert(Owned(0x2A,owned)&&owned);assert(Collect());Tick(context);Tick(context);
    assert(gives==2&&current.existing==2);
    assert(Collect());context.busy=true;Tick(context);assert(cursor==0&&gives==2);context.busy=false;
    Put(block,4,Ptr(block));unsigned readRefs[256]{},count=0;assert(!Inventory(Ptr(hero),readRefs,count));Put(block,4,std::uintptr_t(0));
    Put(items[0],0x58,99u);assert(Owned(0x2A,owned)&&!owned);Put(items[0],0x58,1u);
    failCreate=true;assert(!Grant(queue[0],context)&&current.lastFailure==2&&destroyed==0);failCreate=false;
    failState=true;assert(!Grant(queue[0],context)&&current.lastFailure==4&&destroyed==1);failState=false;
    failAdd=true;assert(!Grant(queue[0],context)&&current.lastFailure==5&&destroyed==2);failAdd=false;
    // A partial native add must never delete the now inventory-owned item.
    partialAdd=true;assert(!Grant(queue[0],context)&&destroyed==2&&ownedCount==3);partialAdd=false;
    grantFirearms=true;
    Put(templates[2],0,executable+0x39A30C);
    assert(Collect()&&total==2); // A loaded template alone grants nothing.
    Put(sourceGun,0,executable+0x39AC7C);Put(sourceGun,0x50,12u);
    Put(sourceGun,0x90,5u);
    Put(ammoTemplate,0,executable+0x398F14);Put(ground,4,Ptr(locator));
    Put(entries,3*0x70+0x60,Ptr(sourceGun));
    assert(Collect()&&total==2); // A scene stub with no loaded model grants nothing.
    Put(sourceGun,0x124,Ptr(ground));
    assert(Collect()&&total==3);
    const auto beforeMissingSource=allocated;
    Put(sourceGun,0x90,0u);
    assert(!Grant(queue[2],context)&&current.lastFailure==7&&allocated==beforeMissingSource);
    Put(sourceGun,0x90,5u);
    Tick(context);Tick(context);Tick(context);
    assert(Owned(0x12,owned)&&owned&&gives==4&&current.given==3&&current.lastFailure==0);
    missingModel=true;
    assert(!Grant(queue[0],context)&&current.lastFailure==7&&destroyed==3&&ownedCount==4);
    Put(pool,4,0x74u);assert(!Collect());
    VirtualFree(exe,0,MEM_RELEASE);
    std::puts("Debug inventory: native factory/state/add ABI, exact refs, opt-in firearm grants, no duplicates, partial add preservation and busy/list guards PASS");
}
