#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "independent_weapon_pair.hpp"
#include "independent_weapon.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static_assert(sizeof(void*)==4,"Native pair normalization requires x86");
namespace IndependentWeaponPair { namespace {
using ResolveFn=std::uintptr_t(__cdecl*)(std::uint32_t);
using RefFn=std::uint32_t(__thiscall*)(void*);
using AddFn=std::uintptr_t(__thiscall*)(void*,std::uint32_t);
using RemoveFn=void(__thiscall*)(void*,std::uint32_t);
using AttachFn=std::uint32_t(__thiscall*)(void*,std::uint32_t);
using SlipFn=void(__thiscall*)(void*);
using StateFn=bool(__thiscall*)(void*,int,void*);
using OwnerFn=void(__thiscall*)(void*,std::uint32_t,void*,bool,bool);
using CountFn=void(__thiscall*)(void*,int);
using ChamberFn=void(__thiscall*)(void*,bool);
using HolsterFn=bool(__thiscall*)(void*,bool);
using SingleFn=bool(__thiscall*)(void*,void*,bool);
using DrawFn=bool(__thiscall*)(void*,std::uint32_t,bool,bool);
using CacheFn=void(__thiscall*)(void*,void*,void*);
using HideFn=void(__thiscall*)(void*,void*,bool);
using TemplateFn=std::uintptr_t(__thiscall*)(void*,void*);
std::uintptr_t executable=0;
ResolveFn resolve=nullptr;RefFn reference=nullptr;AddFn add=nullptr;RemoveFn remove=nullptr;
AttachFn attach[2]{};SlipFn slip[2]{};StateFn state=nullptr;OwnerFn owner=nullptr;
CountFn count=nullptr;ChamberFn chamber=nullptr;HolsterFn holster=nullptr;SingleFn single=nullptr;
DrawFn draw=nullptr;CacheFn cache=nullptr;HideFn hide=nullptr;TemplateFn selectTemplate=nullptr;
struct Prefix {std::uintptr_t rva;const char* hex;};
constexpr Prefix prefixes[]{
    {0xE5BE0,"a1c0a08b0085c07501cc8b442404"},{0xE5BC0,"a1c0a08b0085c07501cc51"},
    {0x1C5400,"51558b6c240c5657558bf9e8d007f2ff"},{0x1C5780,"83ec0c538b5c241457538bf9e84f04f2"},
    {0x2006F0,"538b5c24085657538bf1e8e154eeff"},{0x200760,"538b5c24085657538bf1e87154eeff"},
    {0x11C490,"8bc18b90480300008d884803000050ff"},{0x11C4B0,"8bc18b90c80200008d88c802000050ff"},
    {0x114C70,"568bf18b464c578b7c240c3bf80f841c010000"},
    {0x1113E0,"83ec08538b5c2410568bf18b46583bc3"},
    {0x2D1350,"8b442404898194000000c20400"},{0x10FAE0,"568bf18b06ff90f002000085c07413"},
    {0x200990,"568bf18b863c11000085c0740c8b06ff9094"},
    {0x1FFF20,"56578b7c240c8b078bf18bcfff50348b150c"},
    {0x204AC0,"5156578b7c241085ff8bf174248a44241884"},
    {0x1FBAC0,"56578bf98b87401100008d04808db7441100"},
    {0x1FBA00,"8b81401100008d0480568db1441100008d84"},
    {0x1EC630,"568bf18b4c24088b01ff900003000083f803"}
};
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
    reinterpret_cast<const void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
void* Ptr(std::uintptr_t value){return reinterpret_cast<void*>(value);}
unsigned Nibble(char c){return c<='9'?unsigned(c-'0'):unsigned(c-'a'+10);}
bool Signature(std::uintptr_t at,const char* hex){unsigned char actual[64]{},expected[64]{};
    const auto length=std::strlen(hex);if(length%2||length/2>sizeof(actual))return false;
    for(unsigned i=0;i<length/2;++i){if(!Read(at+i,actual[i]))return false;
        expected[i]=static_cast<unsigned char>(Nibble(hex[2*i])<<4|Nibble(hex[2*i+1]));}
    return GameSignature::MatchAddress(at,actual,expected,length/2);}
bool Same(std::uint32_t ref,std::uintptr_t object){std::uintptr_t buffer=0;return ref&&object&&
    Read(GameAddress::At(executable,0x4BA0C0),buffer)&&buffer&&resolve(ref)==object;}
bool Hands(std::uintptr_t player,std::uint32_t refs[2]){
    for(int h=0;h<2;++h){const auto off=h?0x348u:0x2C8u;unsigned char active=0;
        if(!Read(player+off+0x64,active)||active>1||!Read(player+off+0x60,refs[h]))return false;
        if(!active)refs[h]=0;else if(!refs[h]||!resolve(refs[h]))return false;}
    return !(refs[0]&&refs[0]==refs[1]);
}
// Inventory membership must come from the native REFTAB, never ownership alone.
bool Membership(std::uintptr_t inventory,std::uint32_t ref,bool& found){
    found=false;const auto table=inventory+0x50;std::uintptr_t block=0,tail=0;int per=0,span=0,total=0,words=0;
    if(!Read(table+4,block)||!Read(table+8,tail)||!Read(table+12,per)||!Read(table+16,span)||
       !Read(table+20,total)||!Read(table+24,words)||per<1||per>4096||words<1||words>16||span!=per*words||total<0||total>4096)return false;
    if(!total)return !block&&!tail;
    std::uintptr_t visited[128]{};unsigned visits=0;
    while(block&&total>0){if(visits==128)return false;for(unsigned i=0;i<visits;++i)if(visited[i]==block)return false;visited[visits++]=block;
        std::uintptr_t next=0;int used=0;if(!Read(block+4,next)||!Read(block+8,used)||used<1||used>span||used%words||used/words>total)return false;
        for(int i=0;i<used/words;++i){std::uint32_t value=0;if(!Read(block+16+unsigned(i*words)*4,value))return false;found|=value==ref;}
        total-=used/words;if(!total)return !next&&block==tail;block=next;}
    return false;
}
bool Contains(std::uintptr_t inventory,std::uint32_t ref){bool found=false;return Membership(inventory,ref,found)&&found;}
bool Absent(std::uintptr_t inventory,std::uint32_t ref){bool found=false;return Membership(inventory,ref,found)&&!found;}
bool Weapon(std::uintptr_t object){std::uintptr_t table=0;return Read(object,table)&&
    (table==GameAddress::At(executable,0x3985CC)||table==GameAddress::At(executable,0x39AC7C));}
bool Template(std::uintptr_t object,int type){std::uintptr_t table=0;int actual=0;return Read(object,table)&&
    (table==GameAddress::At(executable,0x399F54)||table==GameAddress::At(executable,0x39A30C))&&Read(object+0x160,actual)&&actual==type;}
bool Scene(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,std::uintptr_t root){
    std::uintptr_t data=0,p=0,sys=0,engine=0,r=0,invOwner=0;
    return Same(playerRef,player)&&Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,p)&&p==player&&
        Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0x90,r)&&r==root&&root&&
        Read(inventory+0x24,invOwner)&&invOwner==player;
}
struct Transaction {
    std::uintptr_t player=0,inventory=0,root=0,aggregate=0,templ=0,entry=0,other=0;
    std::uint32_t playerRef=0,aggregateRef=0,original[2]{},proxyRef[2]{};
    IndependentWeapon::Snapshot source[2]{};IndependentWeapon::Instance fresh[2]{};
    int cached[2]{},aggregateCount=0;bool dual=false,started=false;
    bool Current()const{std::uintptr_t cachedTemplate=0,right=0,left=0;int entries=0;
        return Scene(player,playerRef,inventory,root)&&Same(aggregateRef,aggregate)&&
            Same(source[0].templateRef,templ)&&Same(proxyRef[0],source[0].sourceObject)&&Same(proxyRef[1],source[1].sourceObject)&&
            Read(player+0x1140,entries)&&entries>=1&&entries<=10&&entry>=player+0x1144&&entry<player+0x1144+unsigned(entries)*20&&
            Read(entry,cachedTemplate)&&cachedTemplate==templ&&Read(entry+4,right)&&right==source[0].sourceObject&&
            Read(entry+8,left)&&left==source[1].sourceObject;
    }
    bool Expected(const std::uint32_t expected[2])const{std::uint32_t actual[2]{};return Current()&&Hands(player,actual)&&
        actual[0]==expected[0]&&actual[1]==expected[1];}
    bool SourceAmmo()const{int remaining=-1;if(!Current()||!Read(aggregate+0x94,remaining)||remaining!=aggregateCount)return false;for(const auto& s:source){int actual=-1;unsigned char loaded=0,operations[4]{};
        if(!Read(s.sourceObject+0x94,actual)||actual!=s.count||!Read(s.sourceObject+0x98,loaded)||bool(loaded)!=s.chamber||
           !Read(s.sourceObject+0xA0,operations)||operations[1]||operations[2]||operations[3])return false;}return true;}
    bool SetAmmo(std::uintptr_t object,int value,bool loaded){if(!Current())return false;count(Ptr(object),value);
        if(!Current())return false;chamber(Ptr(object),loaded);int actual=-1;unsigned char actualChamber=0;
        return Current()&&Read(object+0x94,actual)&&actual==value&&Read(object+0x98,actualChamber)&&bool(actualChamber)==loaded;}
    bool SetCache(unsigned index,int value,bool loaded){if(!SetAmmo(source[index].sourceObject,value,loaded))return false;
        cache(Ptr(player),Ptr(templ),Ptr(source[index].sourceObject));int actual=-1;
        return Current()&&Read(entry+(index?16:12),actual)&&actual==value;}
    bool FreshCurrent(unsigned h)const{std::uint32_t itemOwner=0;return Current()&&Same(fresh[h].ref,fresh[h].object)&&
        Read(fresh[h].object+0x58,itemOwner)&&(!itemOwner||itemOwner==playerRef);}
    bool FreshAmmo(unsigned h)const{int actual=-1;unsigned char loaded=0;return FreshCurrent(h)&&
        Read(fresh[h].object+0x94,actual)&&actual==source[1-h].count&&
        Read(fresh[h].object+0x98,loaded)&&bool(loaded)==source[1-h].chamber;}
    bool Cleanup(){
        // Do this for BOTH copies before any detach that could fail. If a
        // native slip refuses, the surviving copy cannot duplicate the ammo
        // already held by the now-holstered aggregate.
        for(unsigned h=0;h<2;++h)if(fresh[h].ref&&(!FreshCurrent(h)||!SetAmmo(fresh[h].object,0,false)))return false;
        for(unsigned h=0;h<2;++h){auto& item=fresh[h];if(!item.ref)continue;if(!FreshCurrent(h))return false;
            std::uint32_t held[2]{};if(!Hands(player,held))return false;
            for(unsigned side=0;side<2;++side)if(held[side]==item.ref){slip[side](Ptr(player));if(!FreshCurrent(h))return false;}
            if(!Hands(player,held)||held[0]==item.ref||held[1]==item.ref)return false;
            if(Contains(inventory,item.ref)){remove(Ptr(inventory),item.ref);if(!FreshCurrent(h)||!Absent(inventory,item.ref))return false;}
            std::uint32_t itemOwner=0;if(!Read(item.object+0x58,itemOwner)||(itemOwner&&itemOwner!=playerRef))return false;
            owner(Ptr(item.object),0,Ptr(root),false,false);if(!FreshCurrent(h)||!Read(item.object+0x58,itemOwner)||itemOwner)return false;
            if(!IndependentWeapon::Destroy(item))return false;
        }return true;
    }
    bool Rollback(){
        if(!Cleanup()||!Current())return false;
        if(!started)return Expected(original);
        // Restore through vanilla drawing. The aggregate sum equals the cache
        // sum, so 5FFC50 never borrows reserve ammo. Restore unequal magazines
        // and chamber bits after its normal balancing/automatic chambering.
        std::uint32_t held[2]{};if(!Hands(player,held))return false;
        for(unsigned h=0;h<2;++h)if(held[h]){if(held[h]!=original[h])return false;slip[h](Ptr(player));if(!Current())return false;}
        if(!Hands(player,held)||held[0]||held[1])return false;
        if(!SetCache(0,source[0].count,source[0].chamber)||!SetCache(1,dual?source[1].count:0,false))return false;
        if(!SetAmmo(aggregate,source[0].count+(dual?source[1].count:0),false))return false;
        if(!Contains(inventory,aggregateRef)){if(!Absent(inventory,aggregateRef)||add(Ptr(inventory),aggregateRef)!=aggregate||!Current()||!Contains(inventory,aggregateRef))return false;}
        if(!draw(Ptr(player),aggregateRef,true,true)||!Current())return false;
        if(!dual){slip[0](Ptr(player));if(!Current()||!Hands(player,held)||held[0])return false;
            hide(Ptr(player),Ptr(templ),true);if(!Current())return false;}
        for(unsigned i=0;i<2;++i){if(!SetCache(i,cached[i],false)||!SetAmmo(source[i].sourceObject,source[i].count,source[i].chamber))return false;}
        if(other){attach[0](Ptr(player),original[0]);if(!Current())return false;}
        return SetAmmo(aggregate,aggregateCount,false)&&Expected(original);
    }
};
bool Capture(Transaction& t){
    if(!Scene(t.player,t.playerRef,t.inventory,t.root)||!Weapon(t.aggregate))return false;
    std::uintptr_t playerTable=0;std::uint32_t aggregateTemplateRef=0,aggregateOwner=0;int value=-1,cheat=1;
    if(!Read(t.player,playerTable)||playerTable!=GameAddress::At(executable,0x390E8C)||!Read(GameAddress::At(executable,0x59BF28),cheat)||cheat||
       !Read(t.aggregate+0x94,value)||value<0||value>100||!Read(t.aggregate+0x50,aggregateTemplateRef)||
       !Read(t.aggregate+0x58,aggregateOwner)||aggregateOwner!=t.playerRef)return false;
    if(value){
        // M13 initialization (6C964D..6C96BC) calls ClearUpgrades/Refill on
        // the already-drawn aggregate and both proxies. Its residual count is
        // shadow state, not a third magazine. Other missions must stay zero.
        std::uintptr_t data=0,level=0,levelTable=0;
        if(!Read(GameAddress::At(executable,0x42083C),data)||!data||!Read(data+0xA48,level)||!level||
           !Read(level,levelTable)||levelTable!=GameAddress::At(executable,0x3B074C))return false;
    }
    t.aggregateCount=value;
    t.aggregateRef=reference(Ptr(t.aggregate));const auto aggregateTemplate=resolve(aggregateTemplateRef);
    if(!Same(t.aggregateRef,t.aggregate)||!Template(aggregateTemplate,3)||!Contains(t.inventory,t.aggregateRef))return false;
    t.templ=selectTemplate(Ptr(t.player),Ptr(aggregateTemplate));if(!t.templ||!Template(t.templ,2))return false;
    int entries=0;if(!Read(t.player+0x1140,entries)||entries<1||entries>10)return false;
    for(int i=0;i<entries;++i){std::uintptr_t candidate=0;const auto entry=t.player+0x1144+unsigned(i)*20;
        if(!Read(entry,candidate))return false;if(candidate==t.templ){if(t.entry)return false;t.entry=entry;}}
    if(!t.entry)return false;
    for(unsigned i=0;i<2;++i){std::uintptr_t object=0;unsigned char proxy=0,operations[4]{};
        if(!Read(t.entry+4+i*4,object)||!Weapon(object)||!Read(object+0x120,proxy)||proxy!=1||
           !Read(object+0xA0,operations)||operations[1]||operations[2]||operations[3])return false;
        t.proxyRef[i]=reference(Ptr(object));if(!IndependentWeapon::Capture(t.proxyRef[i],t.source[i])||t.source[i].templateObject!=t.templ||
           !Read(t.entry+12+i*4,t.cached[i])||t.cached[i]<0||t.cached[i]>10000||!Absent(t.inventory,t.proxyRef[i]))return false;
    }
    if(t.proxyRef[0]==t.proxyRef[1]||t.original[1]!=t.proxyRef[0])return false;
    t.dual=t.original[0]==t.proxyRef[1];
    if(t.original[0]&&!t.dual){t.other=resolve(t.original[0]);std::uint32_t otherOwner=0;
        if(!t.other||!Read(t.other+0x58,otherOwner)||otherOwner!=t.playerRef||!Contains(t.inventory,t.original[0]))return false;}
    for(unsigned i=0;i<2;++i){std::uint32_t itemOwner=0;int itemState=0;const bool held=i==0||t.dual;
        if(!Read(t.source[i].sourceObject+0x58,itemOwner)||itemOwner!=(held?t.playerRef:0)||
           !Read(t.source[i].sourceObject+0x4C,itemState)||itemState!=(held?1:2))return false;}
    return t.Current()&&t.Expected(t.original);
}
}
bool Initialize(std::uintptr_t base){
    if(executable)return executable==base;if(!base)return false;
    for(const auto& p:prefixes)if(!Signature(GameAddress::At(base,p.rva),p.hex))return false;
    executable=base;resolve=reinterpret_cast<ResolveFn>(GameAddress::At(base,0xE5BE0));reference=reinterpret_cast<RefFn>(GameAddress::At(base,0xE5BC0));
    add=reinterpret_cast<AddFn>(GameAddress::At(base,0x1C5400));remove=reinterpret_cast<RemoveFn>(GameAddress::At(base,0x1C5780));
    attach[0]=reinterpret_cast<AttachFn>(GameAddress::At(base,0x200760));attach[1]=reinterpret_cast<AttachFn>(GameAddress::At(base,0x2006F0));
    slip[0]=reinterpret_cast<SlipFn>(GameAddress::At(base,0x11C4B0));slip[1]=reinterpret_cast<SlipFn>(GameAddress::At(base,0x11C490));
    state=reinterpret_cast<StateFn>(GameAddress::At(base,0x114C70));owner=reinterpret_cast<OwnerFn>(GameAddress::At(base,0x1113E0));
    count=reinterpret_cast<CountFn>(GameAddress::At(base,0x2D1350));chamber=reinterpret_cast<ChamberFn>(GameAddress::At(base,0x10FAE0));
    holster=reinterpret_cast<HolsterFn>(GameAddress::At(base,0x200990));single=reinterpret_cast<SingleFn>(GameAddress::At(base,0x1FFF20));
    draw=reinterpret_cast<DrawFn>(GameAddress::At(base,0x204AC0));cache=reinterpret_cast<CacheFn>(GameAddress::At(base,0x1FBAC0));
    hide=reinterpret_cast<HideFn>(GameAddress::At(base,0x1FBA00));selectTemplate=reinterpret_cast<TemplateFn>(GameAddress::At(base,0x1EC630));return true;
}
Result Normalize(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,std::uintptr_t root,std::uint32_t refs[2]){
    Transaction t{};t.player=player;t.playerRef=playerRef;t.inventory=inventory;t.root=root;t.original[0]=refs[0];t.original[1]=refs[1];
    if(!executable||!Read(player+0x113C,t.aggregate))return Result::Failed;if(!t.aggregate)return Result::NoPair;
    if(!Capture(t))return Result::Failed;
    const auto fail=[&]{return t.Rollback()?Result::Failed:Result::RecoveryFailed;};
    // All allocations and inventory insertions precede native holstering.
    for(unsigned h=0;h<2;++h)if(h==1||t.dual){const unsigned i=1-h;
        if(!t.Expected(t.original)||!IndependentWeapon::Create(t.source[i],t.fresh[h]))return fail();
        if(!t.FreshCurrent(h)||add(Ptr(inventory),t.fresh[h].ref)!=t.fresh[h].object||!t.FreshCurrent(h)||
           !Contains(inventory,t.fresh[h].ref))return fail();}
    if(!t.Expected(t.original)||!t.SourceAmmo())return fail();
    if(t.other){slip[0](Ptr(player));const std::uint32_t rightOnly[2]{0,t.original[1]};if(!t.Expected(rightOnly))return fail();}
    t.started=true;
    // Clear only M13's redundant shadow rounds before vanilla holstering
    // adds the two real magazines. Rollback restores the exact original value.
    if(t.aggregateCount&&!t.SetAmmo(t.aggregate,0,false))return fail();
    // 600990 calls the asynchronous single holster despite instant=true.
    const bool stopped=t.dual?holster(Ptr(player),true):single(Ptr(player),Ptr(t.source[0].sourceObject),true);
    std::uintptr_t active=1;std::uint32_t empty[2]{};int sum=-1;
    if(!stopped||!t.Current()||!Read(player+0x113C,active)||active||!t.Expected(empty)||
       !Read(t.aggregate+0x94,sum)||sum!=t.source[0].count+(t.dual?t.source[1].count:0))return fail();
    for(unsigned h=0;h<2;++h)if(t.fresh[h].ref){if(!t.FreshCurrent(h)||!state(Ptr(t.fresh[h].object),1,nullptr)||!t.FreshCurrent(h))return fail();
        attach[h](Ptr(player),t.fresh[h].ref);if(!t.FreshCurrent(h))return fail();}
    if(t.other){attach[0](Ptr(player),t.original[0]);if(!t.Current())return fail();}
    const std::uint32_t expected[2]{t.fresh[0].ref?t.fresh[0].ref:t.original[0],t.fresh[1].ref};
    if(!t.Expected(expected))return fail();
    for(unsigned h=0;h<2;++h)if(t.fresh[h].ref&&!t.FreshAmmo(h))return fail();
    // Consume the aggregate only after both independent attachments succeeded.
    remove(Ptr(inventory),t.aggregateRef);if(!t.Current()||!Absent(inventory,t.aggregateRef))return fail();
    owner(Ptr(t.aggregate),0,Ptr(root),false,false);if(!t.Current()||!state(Ptr(t.aggregate),2,nullptr)||!t.Current())return fail();
    std::uint32_t retiredOwner=1;int retiredState=0;
    if(!Read(t.aggregate+0x58,retiredOwner)||retiredOwner||!Read(t.aggregate+0x4C,retiredState)||retiredState!=2)return fail();
    // An inactive left proxy is hidden/unowned and not inventory ammunition.
    // Vanilla 5FFF20 returns only the active right magazine to the aggregate;
    // stale rounds in its reusable left proxy were already accounted elsewhere.
    if(!t.SetAmmo(t.aggregate,0,false)||!t.SetCache(0,0,false)||!t.SetCache(1,0,false)||!t.Expected(expected))return fail();
    for(unsigned h=0;h<2;++h)if(t.fresh[h].ref){std::uint32_t own=0;if(!t.FreshAmmo(h)||
       !Read(t.fresh[h].object+0x58,own)||own!=playerRef||!Contains(inventory,t.fresh[h].ref))return fail();}
    refs[0]=expected[0];refs[1]=expected[1];return Result::Accepted;
}
Result NormalizeStored(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,std::uintptr_t root,std::uint32_t aggregateRef){
    if(!executable||!Scene(player,playerRef,inventory,root))return Result::Failed;
    std::uint32_t refs[2]{};std::uintptr_t active=0;
    if(!Hands(player,refs)||refs[0]||refs[1]||!Read(player+0x113C,active)||active)return Result::NoPair;
    const auto aggregate=resolve(aggregateRef);std::uint32_t templRef=0,own=0;int itemState=0;
    if(!Weapon(aggregate)||!Contains(inventory,aggregateRef)||!Read(aggregate+0x58,own)||own!=playerRef||
       !Read(aggregate+0x50,templRef)||!Template(resolve(templRef),3)||!Read(aggregate+0x4C,itemState)||
       (itemState!=1&&itemState!=2))return Result::Failed;
    // Vanilla distributes aggregate rounds between the upgraded magazines and
    // reserve. Splitting the aggregate count itself overfills the magazines.
    const bool drawn=draw(Ptr(player),aggregateRef,true,true);
    if(!Scene(player,playerRef,inventory,root)||!Hands(player,refs))return Result::RecoveryFailed;
    Result result=drawn?Normalize(player,playerRef,inventory,root,refs):Result::Failed;
    if(result==Result::Accepted){
        for(unsigned h=0;h<2;++h){const auto object=resolve(refs[h]);
            if(!Same(refs[h],object)||!Contains(inventory,refs[h])||!state(Ptr(object),2,nullptr))return Result::RecoveryFailed;
            slip[h](Ptr(player));
            if(!Scene(player,playerRef,inventory,root)||!Same(refs[h],object))return Result::RecoveryFailed;
        }
        std::uint32_t after[2]{};
        return Hands(player,after)&&!after[0]&&!after[1]?Result::Accepted:Result::RecoveryFailed;
    }
    if(result==Result::RecoveryFailed)return result;
    // A recoverable split failure leaves vanilla proxies drawn. Restore the
    // hidden aggregate instead of exposing a temporary equip to VR gestures.
    if(!Read(player+0x113C,active))return Result::RecoveryFailed;
    if(active&&!holster(Ptr(player),true))return Result::RecoveryFailed;
    if(!Scene(player,playerRef,inventory,root)||!Hands(player,refs)||refs[0]||refs[1])return Result::RecoveryFailed;
    return Result::Failed;
}

}
