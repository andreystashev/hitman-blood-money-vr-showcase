#include "independent_weapon_pair.cpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
template<class T>void Put(void* p,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(p)+off,&value,sizeof(value));}
template<class T>T Get(void* p,unsigned off){T value{};std::memcpy(&value,static_cast<unsigned char*>(p)+off,sizeof(value));return value;}
struct Object {unsigned char bytes[0x200]{};bool alive=true;};
struct Fixture;
Fixture* fixture=nullptr;
std::uintptr_t __cdecl Resolve(std::uint32_t ref);
std::uint32_t __attribute__((thiscall)) Reference(void* p);
struct Fixture {
    unsigned char* exe=nullptr;unsigned char player[0x1400]{},inventory[0x140]{},block[0x100]{},system[0xBC]{},engine[0x94]{},data[0xA4C]{},level[0x650]{};
    Object objects[9]{};std::vector<std::uint32_t> items;
    int shadowCount=0;int reserve=0;int creates=0,destroys=0,adds=0,attaches=0,holsters=0,draws=0,calls=0;
    int failCreate=0,failAdd=0,failAttach=0;bool failRemove=false,changeScene=false,recycleProxy=false,failSlip=false,failOwner=false,changeAmmo=false,foreignOwner=false;
    bool dual=true;std::uint32_t expected[2]{};
    std::uintptr_t P(void* p){return reinterpret_cast<std::uintptr_t>(p);}
    void* O(unsigned ref){return ref==1?static_cast<void*>(player):static_cast<void*>(objects[ref-2].bytes);}
    void Table(){std::memset(block,0,sizeof(block));const auto b=items.empty()?std::uintptr_t(0):P(block);
        Put(inventory,0x54,b);Put(inventory,0x58,b);Put(inventory,0x5C,32);Put(inventory,0x60,32);Put(inventory,0x64,int(items.size()));Put(inventory,0x68,1);
        Put(block,8,int(items.size()));for(unsigned i=0;i<items.size();++i)Put(block,16+4*i,items[i]);}
    void Hold(unsigned h,std::uint32_t ref){const unsigned off=h?0x348:0x2C8;Put(player,off+0x60,ref);Put(player,off+0x64,static_cast<unsigned char>(ref!=0));}
    void Ammo(unsigned ref,int n,bool loaded){Put(O(ref),0x94,n);Put(O(ref),0x98,static_cast<unsigned char>(loaded));}
    void Own(unsigned ref,std::uint32_t value){Put(O(ref),0x58,value);}
    void Native(){++calls;assert(Get<std::uintptr_t>(engine,0x90)==0x1234);assert(objects[3].alive);}
    Fixture(bool pair=true,bool other=false);
    ~Fixture(){VirtualFree(exe,0,MEM_RELEASE);IndependentWeaponPair::executable=0;fixture=nullptr;}
    IndependentWeaponPair::Result Run(){return IndependentWeaponPair::Normalize(P(player),1,P(inventory),0x1234,expected);}
    void Originals(){assert(Get<std::uint32_t>(player,0x3A8)==5);assert(Get<std::uint32_t>(player,0x328)==(dual?6:expected[0]));
        assert(Get<int>(O(5),0x94)==7&&Get<unsigned char>(O(5),0x98));assert(Get<int>(O(6),0x94)==3&&!Get<unsigned char>(O(6),0x98));
        assert(Get<std::uintptr_t>(player,0x113C)==P(O(4)));assert(Get<int>(O(4),0x94)==shadowCount);
        assert(!objects[6].alive&&!objects[7].alive);assert(IndependentWeaponPair::Contains(P(inventory),4));}
};
std::uintptr_t __cdecl Resolve(std::uint32_t ref){if(!fixture||ref<1||ref>10)return 0;if(ref==1)return fixture->P(fixture->player);
    return fixture->objects[ref-2].alive?fixture->P(fixture->O(ref)):0;}
std::uint32_t __attribute__((thiscall)) Reference(void* p){for(unsigned i=1;i<=10;++i)if(Resolve(i)==reinterpret_cast<std::uintptr_t>(p))return i;return 0;}
std::uintptr_t __attribute__((thiscall)) Add(void*,std::uint32_t ref){auto& f=*fixture;f.Native();if(++f.adds==f.failAdd)return 0;
    if(!IndependentWeaponPair::Contains(f.P(f.inventory),ref)){f.items.push_back(ref);f.Table();}f.Own(ref,1);
    if(f.foreignOwner)f.Own(ref,42);
    if(f.changeAmmo&&f.adds==2)f.Ammo(5,6,true);return Resolve(ref);}
void __attribute__((thiscall)) Remove(void*,std::uint32_t ref){auto& f=*fixture;f.Native();if(ref==4&&f.failRemove){f.failRemove=false;return;}
    for(auto i=f.items.begin();i!=f.items.end();++i)if(*i==ref){f.items.erase(i);break;}f.Table();}
std::uint32_t Attach(unsigned h,std::uint32_t ref){auto& f=*fixture;f.Native();if(++f.attaches==f.failAttach)return 0;f.Hold(h,ref);return ref;}
std::uint32_t __attribute__((thiscall)) Left(void*,std::uint32_t ref){return Attach(0,ref);}
std::uint32_t __attribute__((thiscall)) Right(void*,std::uint32_t ref){return Attach(1,ref);}
void __attribute__((thiscall)) SlipLeft(void*){fixture->Native();if(!fixture->failSlip)fixture->Hold(0,0);}
void __attribute__((thiscall)) SlipRight(void*){fixture->Native();fixture->Hold(1,0);}
bool __attribute__((thiscall)) State(void* p,int value,void*){fixture->Native();Put(p,0x4C,value);return true;}
void __attribute__((thiscall)) Owner(void* p,std::uint32_t ref,void* root,bool notify,bool flag){fixture->Native();assert(root==reinterpret_cast<void*>(0x1234)&&!notify&&!flag);
    if(p==fixture->O(4)&&fixture->failOwner){fixture->failOwner=false;return;}Put(p,0x58,ref);}
void __attribute__((thiscall)) Count(void* p,int n){fixture->Native();Put(p,0x94,n);}
void __attribute__((thiscall)) Chamber(void* p,bool loaded){fixture->Native();Put(p,0x98,static_cast<unsigned char>(loaded));}
void __attribute__((thiscall)) Cache(void*,void* templ,void* item){auto& f=*fixture;f.Native();assert(templ==f.O(2));
    const unsigned ref=Reference(item);assert(ref==5||ref==6);Put(f.player,0x1144+(ref==5?12:16),Get<int>(item,0x94));}
void __attribute__((thiscall)) Hide(void*,void* templ,bool skipRight){auto& f=*fixture;f.Native();assert(templ==f.O(2));
    for(unsigned ref=skipRight?6:5;ref<=6;++ref){f.Own(ref,0);Put(f.O(ref),0x4C,2);}}
bool Holster(bool pair){auto& f=*fixture;f.Native();++f.holsters;
    assert(Get<std::uint32_t>(f.player,0x3A8)==5);assert(Get<std::uint32_t>(f.player,0x328)==(pair?6:0));
    int sum=Get<int>(f.O(4),0x94)+Get<int>(f.O(5),0x94);Cache(f.player,f.O(2),f.O(5));if(pair){sum+=Get<int>(f.O(6),0x94);Cache(f.player,f.O(2),f.O(6));}
    f.Ammo(4,sum,false);Hide(f.player,f.O(2),false);f.Hold(0,0);f.Hold(1,0);Put(f.player,0x113C,std::uintptr_t(0));return true;}
bool __attribute__((thiscall)) PairHolster(void*,bool instant){assert(instant);return Holster(true);}
bool __attribute__((thiscall)) SingleHolster(void*,void* item,bool instant){assert(instant&&item==fixture->O(5));return Holster(false);}
bool __attribute__((thiscall)) Draw(void*,std::uint32_t ref,bool instant,bool force){auto& f=*fixture;f.Native();++f.draws;assert(ref==4&&instant&&force);
    const int sum=Get<int>(f.O(4),0x94);const int loaded=sum>16?16:sum;f.reserve+=sum-loaded;
    f.Ammo(5,(loaded+1)/2,loaded>0);f.Ammo(6,loaded/2,loaded>1);Put(f.O(5),0x4C,1);Put(f.O(6),0x4C,1);f.Ammo(4,0,false);f.Own(5,1);f.Own(6,1);f.Hold(1,5);f.Hold(0,6);
    Put(f.player,0x113C,f.P(f.O(4)));return true;}
std::uintptr_t __attribute__((thiscall)) SelectTemplate(void*,void* aggregate){fixture->Native();assert(aggregate==fixture->O(3));return Resolve(2);}
Fixture::Fixture(bool pair,bool other):dual(pair){
    fixture=this;using namespace IndependentWeaponPair;
    exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x59C000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(exe);
    const auto base=P(exe);assert(!Initialize(base));for(const auto& p:prefixes)for(unsigned i=0;p.hex[2*i];++i)exe[p.rva+i]=static_cast<unsigned char>((Nibble(p.hex[2*i])<<4)|Nibble(p.hex[2*i+1]));
    assert(Initialize(base));resolve=Resolve;reference=Reference;add=Add;IndependentWeaponPair::remove=Remove;attach[0]=Left;attach[1]=Right;slip[0]=SlipLeft;slip[1]=SlipRight;
    state=State;owner=Owner;count=Count;chamber=Chamber;holster=PairHolster;single=SingleHolster;draw=Draw;cache=Cache;hide=Hide;selectTemplate=SelectTemplate;
    Put(exe,0x4BA0C0,base);Put(exe,0x420820,P(system));Put(exe,0x42083C,P(data));Put(system,0xB8,P(engine));Put(engine,0x90,std::uintptr_t(0x1234));Put(data,0xA40,P(player));
    Put(player,0,base+0x390E8C);Put(inventory,0x24,P(player));Put(O(2),0,base+0x39A30C);Put(O(2),0x160,2);Put(O(3),0,base+0x39A30C);Put(O(3),0x160,3);
    for(unsigned ref=4;ref<=9;++ref){Put(O(ref),0,base+0x39AC7C);Put(O(ref),0x50,std::uint32_t(ref==4?3:2));Put(O(ref),0x4C,ref==4?2:1);}
    for(unsigned ref=5;ref<=6;++ref)Put(O(ref),0x120,static_cast<unsigned char>(1));
    Ammo(4,0,false);Ammo(5,7,true);Ammo(6,3,false);Own(4,1);Own(5,1);Own(6,dual?1:0);Own(7,1);
    if(!dual)Put(O(6),0x4C,2);
    Put(player,0x113C,P(O(4)));Put(player,0x1140,1);Put(player,0x1144,P(O(2)));Put(player,0x1148,P(O(5)));Put(player,0x114C,P(O(6)));Put(player,0x1150,9);Put(player,0x1154,5);
    expected[0]=dual?6:other?7:0;expected[1]=5;Hold(0,expected[0]);Hold(1,5);items={4};if(other)items.push_back(7);Table();objects[6].alive=objects[7].alive=false;
}
}
namespace IndependentWeapon {
bool Capture(std::uint32_t ref,Snapshot& out){auto& f=*fixture;const auto p=Resolve(ref);if(!p)return false;const int n=Get<int>(f.O(ref),0x94);const bool loaded=Get<unsigned char>(f.O(ref),0x98)!=0;
    if(n<0||(loaded&&!n))return false;out={ref,2,p,Resolve(2),n,loaded};return true;}
bool Create(const Snapshot& s,Instance& out){auto& f=*fixture;f.Native();if(++f.creates==f.failCreate)return false;
    const unsigned ref=unsigned(7+f.creates);assert(ref<=9);f.objects[ref-2].alive=true;f.Own(ref,0);f.Ammo(ref,s.count,s.chamber);Put(f.O(ref),0x4C,2);out={ref,Resolve(ref)};
    if(f.changeScene)Put(f.engine,0x90,std::uintptr_t(0x6789));if(f.recycleProxy)f.objects[3].alive=false;return true;}
bool Destroy(Instance& item){auto& f=*fixture;f.Native();assert(item.ref>=8&&item.ref<=9);assert(Resolve(item.ref)==item.object);assert(!Get<std::uint32_t>(f.O(item.ref),0x58));
    f.objects[item.ref-2].alive=false;item={};++f.destroys;return true;}
}
namespace {
void Success(bool dual,bool other){Fixture f(dual,other);assert(f.Run()==IndependentWeaponPair::Result::Accepted);assert(f.holsters==1&&!f.draws);
    assert(f.expected[1]==(dual?9u:8u));assert(f.expected[0]==(dual?8u:other?7u:0u));
    assert(Get<int>(f.O(f.expected[1]),0x94)==7&&Get<unsigned char>(f.O(f.expected[1]),0x98));
    if(dual)assert(Get<int>(f.O(f.expected[0]),0x94)==3&&!Get<unsigned char>(f.O(f.expected[0]),0x98));
    assert(!IndependentWeaponPair::Contains(f.P(f.inventory),4));assert(!Get<int>(f.O(4),0x94)&&!Get<int>(f.O(5),0x94)&&!Get<int>(f.O(6),0x94));
    assert(!Get<int>(f.player,0x1150)&&!Get<int>(f.player,0x1154));assert(!Get<std::uintptr_t>(f.player,0x113C));
}
void RequiemEquippedPair(){
    {
        Fixture f;f.Ammo(4,9,false);f.Ammo(5,9,true);f.Ammo(6,9,true);
        Put(f.data,0xA48,f.P(f.level));Put(f.level,0,f.P(f.exe)+0x3B074C);
        assert(f.Run()==IndependentWeaponPair::Result::Accepted);
        assert(f.expected[0]==8&&f.expected[1]==9);
        assert(Get<int>(f.O(8),0x94)==9&&Get<int>(f.O(9),0x94)==9);
        assert(Get<unsigned char>(f.O(8),0x98)&&Get<unsigned char>(f.O(9),0x98));
        assert(Get<int>(f.O(4),0x94)==0&&f.reserve==0);
    }
    for(int failure:{0,1,2,3}){
        Fixture f;f.shadowCount=9;f.Ammo(4,9,false);
        Put(f.data,0xA48,f.P(f.level));Put(f.level,0,f.P(f.exe)+0x3B074C);
        // Idle FireEnd latches may already be set by native scripted input.
        Put(f.O(5),0xA0,static_cast<unsigned char>(1));Put(f.O(6),0xA0,static_cast<unsigned char>(1));
        if(failure==1)f.failCreate=2;else if(failure==2)f.failAttach=2;else if(failure==3)f.failRemove=true;
        const auto result=f.Run();
        if(failure){assert(result==IndependentWeaponPair::Result::Failed);f.Originals();assert(!f.reserve);}
        else{
            assert(result==IndependentWeaponPair::Result::Accepted&&f.holsters==1&&!f.draws);
            assert(f.expected[0]==8&&f.expected[1]==9);
            assert(Get<int>(f.O(8),0x94)==3&&Get<int>(f.O(9),0x94)==7&&!f.reserve);
            assert(!Get<int>(f.O(4),0x94)&&!IndependentWeaponPair::Contains(f.P(f.inventory),4));
        }
    }
}
void StoredLoadout(){
    for(int initial:{1,2})for(int total:{9,60}){
        Fixture f;assert(Holster(true));f.holsters=0;f.Ammo(4,total,false);Put(f.O(4),0x4C,initial);
        const auto result=IndependentWeaponPair::NormalizeStored(f.P(f.player),1,f.P(f.inventory),0x1234,4);
        assert(result==IndependentWeaponPair::Result::Accepted&&f.draws==1&&f.holsters==1);
        assert(!Get<std::uint32_t>(f.player,0x328)&&!Get<std::uint32_t>(f.player,0x3A8));
        assert(Get<int>(f.O(8),0x4C)==2&&Get<int>(f.O(9),0x4C)==2);
        assert(Get<int>(f.O(8),0x94)<=8&&Get<int>(f.O(9),0x94)<=8);
        assert(Get<int>(f.O(8),0x94)+Get<int>(f.O(9),0x94)+f.reserve==total);
        assert(IndependentWeaponPair::Contains(f.P(f.inventory),8)&&IndependentWeaponPair::Contains(f.P(f.inventory),9));
    }
    {Fixture failed;assert(Holster(true));failed.failCreate=2;
        assert(IndependentWeaponPair::NormalizeStored(failed.P(failed.player),1,failed.P(failed.inventory),0x1234,4)==IndependentWeaponPair::Result::Failed);
        assert(!Get<std::uint32_t>(failed.player,0x328)&&!Get<std::uint32_t>(failed.player,0x3A8));
        assert(Get<int>(failed.O(4),0x94)==10&&!failed.objects[6].alive&&!failed.objects[7].alive);
    }
    Fixture f;const auto before=f.calls;
    assert(IndependentWeaponPair::NormalizeStored(f.P(f.player),1,f.P(f.inventory),0x1234,4)==IndependentWeaponPair::Result::NoPair);
    assert(f.calls==before);
}
void Rollbacks(){for(unsigned mode=0;mode<4;++mode){Fixture f;switch(mode){case 0:f.failCreate=2;break;case 1:f.failAdd=2;break;case 2:f.failAttach=2;break;default:f.failRemove=true;}
        assert(f.Run()==IndependentWeaponPair::Result::Failed);f.Originals();assert(f.draws==(mode>=2?1:0));}
    for(bool other:{false,true}){Fixture f(false,other);f.failAttach=1;assert(f.Run()==IndependentWeaponPair::Result::Failed);f.Originals();assert(f.draws==1);}
    {Fixture f;f.failOwner=true;assert(f.Run()==IndependentWeaponPair::Result::Failed);f.Originals();}
    {Fixture f;f.failAttach=2;f.failSlip=true;assert(f.Run()==IndependentWeaponPair::Result::RecoveryFailed);
        assert(Get<std::uint32_t>(f.player,0x328)==8&&f.objects[6].alive);assert(!f.destroys&&!f.draws);
        assert(!Get<int>(f.O(8),0x94)&&!Get<int>(f.O(9),0x94));assert(Get<int>(f.O(4),0x94)==10);}
    {Fixture f;f.changeAmmo=true;assert(f.Run()==IndependentWeaponPair::Result::Failed);assert(!f.holsters&&!f.draws&&f.destroys==2);
        assert(Get<int>(f.O(5),0x94)==6);}
}
void Guarded(){for(unsigned mode=0;mode<6;++mode){Fixture f;switch(mode){case 0:Put(f.exe,0x59BF28,1);break;case 1:f.Ammo(4,2,false);break;
            case 2:Put(f.O(5),0xA1,static_cast<unsigned char>(1));break;case 3:f.Ammo(5,0,true);break;case 4:Put(f.O(5),0xA3,static_cast<unsigned char>(1));break;default:Put(f.player,0x1140,11);}
        assert(f.Run()==IndependentWeaponPair::Result::Failed&&!f.creates&&!f.holsters);}
    {Fixture f;f.changeScene=true;assert(f.Run()==IndependentWeaponPair::Result::RecoveryFailed);assert(f.creates==1&&!f.adds&&!f.holsters&&!f.destroys);}
    {Fixture f;f.recycleProxy=true;assert(f.Run()==IndependentWeaponPair::Result::RecoveryFailed);assert(f.creates==1&&!f.adds&&!f.holsters&&!f.destroys);}
    {Fixture f;f.foreignOwner=true;assert(f.Run()==IndependentWeaponPair::Result::RecoveryFailed);
        assert(Get<std::uint32_t>(f.O(8),0x58)==42&&Get<int>(f.O(8),0x94)==3&&!f.destroys&&!f.holsters);}
    {Fixture f;Put(f.player,0x113C,std::uintptr_t(0));assert(f.Run()==IndependentWeaponPair::Result::NoPair&&!f.creates);}
}
}
int main(){
    IndependentWeaponPair::RecoveryGate gate;
    const std::uint32_t held[2]{17,18},changed[2]{17,0};
    assert(gate.Observe(held));gate.Block();
    // No observation is made when the native hand read fails. Its first
    // eventual valid result establishes a baseline, never authorizes retry.
    assert(!gate.Observe(held)&&!gate.Observe(held));
    assert(gate.Observe(changed)&&gate.Observe(changed));
    gate.Block();assert(!gate.Observe(changed));gate={};assert(gate.Observe(changed));
    RequiemEquippedPair();StoredLoadout();Success(true,false);Success(false,false);Success(false,true);Rollbacks();Guarded();
    std::puts("Native pair normalization: exact per-hand ammo/chamber, independent inventory, cached proxy retirement, single/dual rollback, ordinary offhand, stale scene/ref guards PASS");}
