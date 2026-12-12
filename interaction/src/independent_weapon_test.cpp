#include "independent_weapon.cpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
template<class T> void Put(void* base,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(base)+off,&value,sizeof(value));}
struct Entry {unsigned char* memory=nullptr;std::uint32_t ref=0;bool alive=false;};
Entry entries[4]{};unsigned createCalls=0,upgradeCalls=0,destroyCalls=0;bool failState=false,makeProxy=false,failCreate=false;
std::uintptr_t __cdecl MockResolve(std::uint32_t ref){for(auto& e:entries)if(e.alive&&e.ref==ref)return reinterpret_cast<std::uintptr_t>(e.memory);return 0;}
std::uint32_t __attribute__((thiscall)) MockRef(void* p){for(auto& e:entries)if(e.alive&&e.memory==p)return e.ref;return 0;}
std::uintptr_t __attribute__((thiscall)) MockCreate(void* templ,void* scene,std::uint32_t group,bool overrideNpc,bool visibleNpc){
    ++createCalls;assert(templ==entries[0].memory&&scene==reinterpret_cast<void*>(0x1234));
    assert(group==0x4954454D&&!overrideNpc&&!visibleNpc);if(failCreate)return 0;
    auto& e=entries[2];e.alive=true;std::memset(e.memory,0,0x1C0);
    Put(e.memory,0,IndependentWeapon::executable+0x39AC7C);Put(e.memory,0x50,entries[0].ref);
    Put(e.memory,0x90,entries[3].ref);Put(e.memory,0x4C,1);e.memory[0x120]=makeProxy?1:0;return reinterpret_cast<std::uintptr_t>(e.memory);
}
void __attribute__((thiscall)) MockUpgrade(void* item,char independent){assert(item==entries[2].memory&&independent==1);++upgradeCalls;Put(item,0x15C,0x9u);int capacity=0;std::memcpy(&capacity,entries[3].memory+0x74,4);Put(entries[3].memory,0x74,capacity*2);}
void __attribute__((thiscall)) MockRestoreClip(void* item,int count){assert(item==entries[2].memory);Put(entries[3].memory,0x74,count);}
void __attribute__((thiscall)) MockCount(void* item,int count){Put(item,0x94,count);}
void __attribute__((thiscall)) MockChamber(void* item,bool loaded){Put(item,0x98,static_cast<unsigned char>(loaded));}
bool __attribute__((thiscall)) MockState(void* item,int state,void* arg){assert(state==2&&!arg);if(failState)return false;Put(item,0x4C,state);return true;}
void __attribute__((thiscall)) MockDestroy(void* item){
    ++destroyCalls;assert(item==entries[2].memory);entries[2].alive=false;
}
struct Fixture {
    unsigned char* exe=nullptr;unsigned char templ[0x200]{},source[0x1C0]{},fresh[0x1C0]{},ammo[0x90]{},system[0xBC]{},engine[0x94]{};
    Fixture(){
        using namespace IndependentWeapon;
        exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x4BB000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(exe);
        executable=0;const auto base=reinterpret_cast<std::uintptr_t>(exe);assert(!Initialize(base));
        for(const auto& p:prefixes)for(unsigned i=0;p.hex[i*2];++i)exe[p.rva+i]=static_cast<unsigned char>((Nibble(p.hex[i*2])<<4)|Nibble(p.hex[i*2+1]));
        assert(Initialize(base));resolve=MockResolve;reference=MockRef;create=MockCreate;upgrades=MockUpgrade;
        restoreClip=MockRestoreClip;setCount=MockCount;setChamber=MockChamber;setState=MockState;destroy=MockDestroy;
        createCalls=upgradeCalls=destroyCalls=0;failState=makeProxy=failCreate=false;
        entries[0]={templ,100,true};entries[1]={source,101,true};entries[2]={fresh,102,false};entries[3]={ammo,103,true};Put(ammo,0,base+0x398F14);Put(ammo,0x74,18);
        Put(exe,0x4BA0C0,base);Put(exe,0x420820,reinterpret_cast<std::uintptr_t>(system));
        Put(system,0xB8,reinterpret_cast<std::uintptr_t>(engine));Put(engine,0x90,std::uintptr_t(0x1234));
        Put(templ,0,base+0x39A30C);Put(templ,0x160,2);
        Put(source,0,base+0x39AC7C);Put(source,0x50,entries[0].ref);Put(source,0x58,std::uint32_t(55));
        Put(source,0x94,7);source[0x98]=source[0x120]=1;
    }
    ~Fixture(){VirtualFree(exe,0,MEM_RELEASE);IndependentWeapon::executable=0;}
};
void ExactAmmoAndOwnership(){
    Fixture f;using namespace IndependentWeapon;Snapshot s{};Instance item{};
    assert(Capture(101,s)&&s.count==7&&s.chamber&&s.sourceObject==reinterpret_cast<std::uintptr_t>(f.source));
    assert(Create(s,item)&&item.ref==102&&createCalls==1&&upgradeCalls==1&&!f.fresh[0x120]);
    int count=0,state=0;std::memcpy(&count,f.fresh+0x94,4);std::memcpy(&state,f.fresh+0x4C,4);
    assert(count==7&&state==2&&f.fresh[0x98]&&f.source[0x120]);
    assert(!Create(s,item)&&createCalls==1); // Never overwrite an outstanding transaction.
    Put(f.fresh,0x58,std::uint32_t(55));assert(!Destroy(item)&&!destroyCalls);
    Put(f.fresh,0x58,std::uint32_t(0));assert(Destroy(item)&&destroyCalls==1&&!item.ref&&!item.object);
}
void SharedCapacityDoesNotCompound(){
    Fixture f;using namespace IndependentWeapon;Snapshot s{};assert(Capture(101,s));
    for(int expected:{9,18}){
        Put(f.ammo,0x74,expected);
        for(int clone=0;clone<4;++clone){Instance item{};assert(Create(s,item));
            int actual=0;std::memcpy(&actual,f.ammo+0x74,4);assert(actual==expected);
            unsigned upgrades=0;std::memcpy(&upgrades,f.fresh+0x15C,4);assert(upgrades==0x9u&&f.fresh[0x120]==0);assert(Destroy(item));
        }
    }
}
void RejectStaleAndUnrelated(){
    for(unsigned reason=0;reason<5;++reason){Fixture f;using namespace IndependentWeapon;Snapshot s{};Instance item{};assert(Capture(101,s));
        switch(reason){case 0:Put(f.source,0x94,6);break;case 1:entries[1].alive=false;break;
            case 2:Put(f.templ,0x160,3);break;case 3:f.source[0xA1]=1;break;default:entries[0].alive=false;}
        assert(!Create(s,item)&&!createCalls&&!item.ref);
    }
    {Fixture f;using namespace IndependentWeapon;Snapshot s{};f.source[0xA2]=1;assert(!Capture(101,s));}
}
void FactoryRollback(){
    for(unsigned reason=0;reason<3;++reason){Fixture f;using namespace IndependentWeapon;Snapshot s{};Instance item{};assert(Capture(101,s));
        failState=reason==0;makeProxy=reason==1;failCreate=reason==2;
        assert(!Create(s,item)&&!item.ref&&!item.object);assert(destroyCalls==(reason==2?0u:1u));
    }
    {Fixture f;using namespace IndependentWeapon;Snapshot s{};Instance item{};assert(Capture(101,s)&&Create(s,item));
        entries[2].alive=false;assert(!Destroy(item)&&!destroyCalls);} // Exact ref must still resolve.
}
void AggregateTemplate(){
    Fixture f;using namespace IndependentWeapon;Snapshot s{};Instance item{};
    assert(CaptureTemplate(reinterpret_cast<std::uintptr_t>(f.templ),s)&&!s.sourceRef&&!s.sourceObject);
    s.count=3;s.chamber=false;assert(Create(s,item));assert(!f.fresh[0x98]);assert(Destroy(item));
    Put(f.templ,0x160,3);assert(!CaptureTemplate(reinterpret_cast<std::uintptr_t>(f.templ),s));
}
}
int main(){SharedCapacityDoesNotCompound();ExactAmmoAndOwnership();RejectStaleAndUnrelated();FactoryRollback();AggregateTemplate();
    std::puts("Independent weapon factory: native signatures, source/template identity, ordinary upgrades, exact ammo/chamber, rollback and owner guards PASS");}
