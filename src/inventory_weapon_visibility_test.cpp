#include "inventory_weapon_visibility.cpp"
#include <cassert>
#include <cstdio>
using namespace InventoryWeaponVisibility;
namespace {
unsigned char buffer[0x20]{},pool[0x20]{},locators[8*0x70]{},ids[16]{},data[0x6980]{},player[0x1100]{};
unsigned char items[2][0x84]{},entry[0x9c]{},table[0x40]{},view[0x20]{};
bool vr=true,inventory=true;unsigned nativeCalls=0,nativeCount=3;
void* instances[3]{};
template<class T> void Put(void* p,unsigned offset,T value){std::memcpy(static_cast<unsigned char*>(p)+offset,&value,sizeof(value));}
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
unsigned char* Base(unsigned index){return locators+index*0x70;}
std::uint32_t Ref(unsigned index,unsigned generation=2){return generation*8+index+1;}
bool ActiveFixture(){return vr&&inventory;}
unsigned __thiscall NativeFixture(void* object,void* output,void* notify){
    assert(object==entry&&output==instances&&notify==view);++nativeCalls;
    assert(MirrorPass()==view[0x10]);
    instances[0]=reinterpret_cast<void*>(0x1234);instances[1]=reinterpret_cast<void*>(0x2345);instances[2]=reinterpret_cast<void*>(0x3456);
    return nativeCount;
}
}
int main(){
    auto* image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x500000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(image);
    const auto exe=Ptr(image);
    Put(image,0x4ba0c0,Ptr(buffer));Put(buffer,0xc,Ptr(pool));Put(pool,4,0x70u);Put(pool,8,8u);
    Put(pool,0xc,Ptr(locators));Put(pool,0x10,Ptr(ids));
    for(unsigned i=0;i<8;++i)Put(ids,i*2,std::int16_t(2));
    Put(image,0x42083c,Ptr(data));Put(data,0xa40,Ptr(player));Put(player,4,Ptr(Base(0)));Put(Base(0),0x60,Ptr(player));
    for(unsigned h=0;h<2;++h){
        Put(player,(h?0x348:0x2c8)+0x60,Ref(h+1));Put(player,(h?0x348:0x2c8)+0x64,std::uint8_t(1));
        Put(Base(h+1),0x60,Ptr(items[h]));Put(items[h],4,Ptr(Base(h+1)));Put(items[h],0x58,Ref(0));
    }
    Put(entry,0,Ptr(table));Put(table,0x28,exe+0x767b0);Put(entry,0x8c,Ptr(Base(1)));view[0x11]=1;
    Put(Base(3),0x50,Ptr(Base(1))); // Child silencer/upgrade mesh.
    // Use the actual supported entry prologue and MinHook installation. Its
    // harmless tail restores the native stack before entering the fixture.
    auto* target=image+CollectRva;std::memcpy(target,CollectSignature,sizeof(CollectSignature));
    const unsigned char restore[]{0x5f,0x5e,0x83,0xc4,0x08,0xe9};
    std::memcpy(target+sizeof(CollectSignature),restore,sizeof(restore));
    Put(target,unsigned(sizeof(CollectSignature)+sizeof(restore)),std::uint32_t(Ptr(reinterpret_cast<void*>(&NativeFixture))-
        Ptr(target)-sizeof(CollectSignature)-sizeof(restore)-4));
    DWORD protection=0;assert(VirtualProtect(target,32,PAGE_EXECUTE_READ,&protection));
    FlushInstructionCache(GetCurrentProcess(),target,32);
    assert(MH_Initialize()==MH_OK);assert(Install(exe,ActiveFixture));
    const auto collect=reinterpret_cast<Collect>(target);
    const auto draw=[&](){const auto calls=nativeCalls;const auto count=collect(entry,instances,view);
        assert(nativeCalls==calls+1&&instances[0]==reinterpret_cast<void*>(0x1234)&&MirrorPass()==-1);return count;};
    unsigned char savedPlayer[sizeof(player)],savedItems[sizeof(items)],savedLocators[sizeof(locators)];
    std::memcpy(savedPlayer,player,sizeof(player));std::memcpy(savedItems,items,sizeof(items));std::memcpy(savedLocators,locators,sizeof(locators));
    assert(draw()==0&&draw()==0); // Both eyes discard world-held instances.
    assert(!std::memcmp(savedPlayer,player,sizeof(player))&&!std::memcmp(savedItems,items,sizeof(items))&&
        !std::memcmp(savedLocators,locators,sizeof(locators))); // No persistent engine mutation.
    Put(entry,0x8c,Ptr(Base(2)));assert(draw()==0); // Left/right active hand items.
    Put(entry,0x8c,Ptr(Base(3)));assert(draw()==0); // Child upgrade geometry.
    Put(entry,0x8c,Ptr(Base(4)));assert(draw()==3); // Loose/NPC weapon.
    Put(entry,0x8c,Ptr(Base(0)));assert(draw()==3); // Player's body is independently classified.
    Put(entry,0x8c,Ptr(Base(1)));view[0x10]=1;assert(draw()==3);view[0x10]=0; // Mirror.
    view[0x11]=0;assert(draw()==3);view[0x11]=1; // Same item in inventory preview/auxiliary view.
    inventory=false;assert(draw()==3);inventory=true; // Close inventory or open another menu.
    vr=false;assert(draw()==3);vr=true; // Desktop retains native submission.
    player[0x32c]=0;assert(draw()==3);player[0x32c]=1; // Holstered/dropped item.
    Put(ids,2,std::int16_t(3));assert(draw()==3);Put(ids,2,std::int16_t(2)); // Reused locator cannot satisfy a stale REF.
    Put(items[0],0x58,Ref(4));assert(draw()==3);Put(items[0],0x58,Ref(0)); // Foreign owner.
    Put(items[0],4,Ptr(Base(4)));assert(draw()==3);Put(items[0],4,Ptr(Base(1))); // Backlink must agree.
    Put(player,0x328,0x40000000u+8*0x70u);assert(draw()==3); // Out-of-pool compressed REF.
    Put(player,0x328,0x40000000u+0x70u);assert(draw()==0); // Valid native compressed REF.
    Put(player,0x328,Ref(1));Put(table,0x28,exe+0x77740);assert(draw()==3);Put(table,0x28,exe+0x767b0); // Other entry layouts.
    nativeCount=0;assert(draw()==0);nativeCount=3;
    inventory=false;assert(draw()==3);inventory=true;assert(draw()==0); // Immediate restoration/reopen.
    const auto failed=[](std::uintptr_t,auto&){return false;};
    assert(!HeldEntry(exe,Ptr(entry),Ptr(view),failed)&&!Locator(exe,Ref(1),failed));
    assert(nativeCalls==20&&Snapshot().rejected==6);
    assert(MH_DisableHook(MH_ALL_HOOKS)==MH_OK);assert(MH_Uninitialize()==MH_OK);VirtualFree(image,0,MEM_RELEASE);
    std::puts("Inventory weapon visibility: native hooked thiscall route, both hands/eyes, child meshes, preview/mirror isolation, stale references and unchanged ownership PASS");
}
