#include "../../src/runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "../../src/native_weapon_art.hpp"
#include <windows.h>
#include "melee_debug_inventory.hpp"
#include "physical_melee_logic.hpp"
#include <cstdio>
#include <cstring>
#include <cwchar>
static_assert(sizeof(void*)==4,"Native debug inventory requires x86");
namespace MeleeDebugInventory {namespace {
std::uintptr_t executable=0,player=0,scene=0;unsigned playerRef=0;
DWORD thread=0,readyAt=0;bool issued=false,keyDown=false,grantMelee=false,grantFirearms=false;
using ResolveFn=std::uintptr_t(__cdecl*)(unsigned);
using RefFn=unsigned(__thiscall*)(void*);
using FindFn=void*(__thiscall*)(void*,const char*);
using CreateFn=std::uintptr_t(__thiscall*)(void*,void*,unsigned,bool,bool);
using StateFn=bool(__thiscall*)(void*,int,void*);
using AddFn=void*(__thiscall*)(void*,unsigned);
using DestroyFn=void(__thiscall*)(void*);
using CountFn=void(__thiscall*)(void*,int);
using CapacityFn=int(__thiscall*)(void*);
ResolveFn resolve=nullptr;RefFn reference=nullptr;FindFn find=nullptr;
CreateFn create=nullptr;StateFn setState=nullptr;AddFn add=nullptr;DestroyFn destroy=nullptr;CountFn setCount=nullptr;
struct Template {unsigned ref=0;std::uintptr_t object=0;int type=-1;unsigned source=0;} queue[64]{};
unsigned cursor=0,total=0;Stats current{},published{};SRWLOCK lock=SRWLOCK_INIT;std::wstring logPath;
template<class T>bool Read(std::uintptr_t at,T& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
bool Slot(std::uintptr_t object,unsigned offset,unsigned rva){std::uintptr_t table=0,fn=0;return Read(object,table)&&table&&Read(table+offset,fn)&&fn==GameAddress::At(executable,rva);}
bool Prefix(unsigned rva,const char* hex){for(unsigned i=0;hex[i*2];++i){const auto d=[](char c){return c<='9'?c-'0':c-'a'+10;};unsigned char b=0;
    if(!Read(GameAddress::At(executable,rva)+i,b)||unsigned(b)!=GameSignature::Byte(rva+i,(d(hex[i*2])<<4)|d(hex[i*2+1])))return false;}return true;}
bool Wanted(int type){
    if(ItemPolicy::Firearm(type))return grantFirearms&&type!=3; // Native aggregate, not a physical Silverballer.
    return grantMelee&&(PhysicalMeleeLogic::Weapon(type)!=PhysicalMeleeLogic::Family::None||type==0x26||
        (type>=0x2C&&type<=0x2F)||(type>=0x33&&type<=0x36));
}
bool TemplateType(std::uintptr_t object,int& type){std::uintptr_t table=0;
    return Read(object,table)&&(table==GameAddress::At(executable,0x399F54)||
        (grantFirearms&&table==GameAddress::At(executable,0x39A30C)))&&Read(object+0x160,type)&&Wanted(type);}
bool WeaponInstance(std::uintptr_t object,bool customAllowed){
    std::uintptr_t table=0;
    return Read(object,table)&&(table==GameAddress::At(executable,0x3985CC)||
        (customAllowed&&table==GameAddress::At(executable,0x39AC7C)));
}
struct FirearmAssets {std::uint32_t model=0,ammo=0;};
bool ReadFirearmAssets(std::uintptr_t object,FirearmAssets& assets){
    assets.model=NativeWeaponArt::Ground(executable,object,[](auto at,auto& value){return Read(at,value);});
    return assets.model&&Read(object+0x90,assets.ammo)&&assets.ammo&&resolve(assets.ammo);
}
bool Scene(const InteractionGame::Context& context,std::uintptr_t& root){std::uintptr_t data=0,live=0,sys=0,engine=0;unsigned char paused=1;
    return context.playerRef&&resolve(context.playerRef)==context.player&&Read(GameAddress::At(executable,0x42083C),data)&&data&&
        Read(data+0xA40,live)&&live==context.player&&Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&
        Read(engine+0xBC,paused)&&!paused&&Read(engine+0x90,root)&&root&&Slot(context.player,0x100,0xE6FC0);}
bool Inventory(std::uintptr_t hero,unsigned (&refs)[256],unsigned& count,std::uintptr_t* instance=nullptr){
    count=0;const auto inv=reinterpret_cast<std::uintptr_t>(find(reinterpret_cast<void*>(hero),"Inventory"));std::uintptr_t owner=0,block=0,tail=0;
    int per=0,words=0,blockWords=0,totalRefs=0;
    if(!inv||!Read(inv+0x24,owner)||owner!=hero||!Read(inv+0x54,block)||!Read(inv+0x58,tail)||!Read(inv+0x5C,per)||
       !Read(inv+0x60,blockWords)||!Read(inv+0x64,totalRefs)||!Read(inv+0x68,words)||per<1||per>4096||words<1||words>16||
       blockWords!=per*words||totalRefs<0||totalRefs>256)return false;
    if(instance)*instance=inv;
    if(!totalRefs)return !block&&!tail;
    std::uintptr_t visited[128]{};unsigned visits=0;int remaining=totalRefs;
    while(block&&remaining>0){
        if(visits==128)return false;for(unsigned i=0;i<visits;++i)if(visited[i]==block)return false;visited[visits++]=block;
        std::uintptr_t next=0;int used=0;
        if(!Read(block+4,next)||!Read(block+8,used)||used<1||used>blockWords||used%words||used/words>remaining)return false;
        for(int i=0;i<used/words;++i)if(!Read(block+0x10+i*words*4,refs[count++]))return false;
        remaining-=used/words;if(!remaining)return !next&&block==tail;block=next;
    }
    return false;
}
bool Owned(int type,bool& owned){unsigned refs[256]{},count=0;owned=false;if(!Inventory(player,refs,count))return false;
    for(unsigned i=0;i<count;++i){const auto object=resolve(refs[i]);unsigned owner=0,templ=0;int found=-1;
        if(object&&Read(object+0x58,owner)&&owner==playerRef&&Read(object+0x50,templ)&&TemplateType(resolve(templ),found)&&found==type)owned=true;}
    return true;
}
bool Grant(const Template& item,const InteractionGame::Context& context){
    current.lastFailure=1;
    unsigned refs[256]{},count=0,hands[2]{};std::uintptr_t inventory=0,root=0;
    if(!Scene(context,root)||root!=scene||!Inventory(player,refs,count,&inventory)||
       !Read(player+0x328,hands[0])||!Read(player+0x3A8,hands[1]))return false;
    const bool firearm=ItemPolicy::Firearm(item.type);
    FirearmAssets loaded{};
    if(firearm){
        const auto source=item.source?resolve(item.source):0;
        unsigned sourceTemplate=0;
        if(!WeaponInstance(source,true)||!Read(source+0x50,sourceTemplate)||sourceTemplate!=item.ref||!ReadFirearmAssets(source,loaded)){
            current.lastFailure=7;return false;
        }
    }
    current.lastFailure=2;
    const auto object=create(reinterpret_cast<void*>(item.object),reinterpret_cast<void*>(scene),0x4954454D,false,false);
    if(!object)return false;
    if(object==item.object||!WeaponInstance(object,firearm)){current.lastFailure=3;return false;}
    const auto ref=reference(reinterpret_cast<void*>(object));
    const auto same=[&]{return ref&&resolve(ref)==object;};
    const auto unowned=[&]{unsigned owner=0;return same()&&Read(object+0x58,owner)&&!owner;};
    const auto fail=[&]{
        // Never delete an inventory-owned or recycled object after a partial add.
        if(unowned())destroy(reinterpret_cast<void*>(object));return false;
    };
    const auto matchesLoaded=[&]{
        if(!firearm)return NativeWeaponArt::Ground(executable,object,[](auto at,auto& value){return Read(at,value);})!=0;
        FirearmAssets created{};
        return ReadFirearmAssets(object,created)&&created.model==loaded.model&&created.ammo==loaded.ammo;
    };
    current.lastFailure=3;unsigned templ=0;
    if(!same()||!Read(object+0x50,templ)||templ!=item.ref||!unowned())return fail();
    if(!matchesLoaded()){current.lastFailure=7;return fail();}
    // Same native template factory / stored state / AddItem lifecycle already
    // used for independent weapons. No cheat message or player equip action.
    int countToGive=1;
    if(firearm&&Slot(object,0x2F8,0x10FA20)&&Prefix(0x10FA20,"568bf18b465085c074248b06ff90e4020000")){
        const int capacity=reinterpret_cast<CapacityFn>(GameAddress::At(executable,0x10FA20))(reinterpret_cast<void*>(object));
        if(capacity>0&&capacity<=512)countToGive=capacity;
    }
    setCount(reinterpret_cast<void*>(object),countToGive);
    current.lastFailure=4;
    if(!same()||!setState(reinterpret_cast<void*>(object),2,nullptr)||!unowned()||
       !Scene(context,root)||root!=scene)return fail();
    if(!matchesLoaded()){current.lastFailure=7;return fail();}
    current.lastFailure=5;
    const auto added=reinterpret_cast<std::uintptr_t>(add(reinterpret_cast<void*>(inventory),ref));
    unsigned left=0,right=0,owner=0,state=0;
    if(added!=object||!same()||!Read(object+0x58,owner)||owner!=playerRef||!Read(object+0x4C,state)||state!=2||
       !Scene(context,root)||root!=scene||!Inventory(player,refs,count)||!Read(player+0x328,left)||!Read(player+0x3A8,right)||
       left!=hands[0]||right!=hands[1])return fail();
    current.lastFailure=6;
    for(unsigned i=0;i<count;++i)if(refs[i]==ref){current.lastFailure=0;return true;}
    return fail();
}
void Publish(){current.pending=total-cursor;AcquireSRWLockExclusive(&lock);published=current;ReleaseSRWLockExclusive(&lock);}
void Log(const char* event,int type){FILE* f=RuntimePaths::OpenLog(logPath);if(!f)return;
    std::fprintf(f,"tick=%lu event=%s type=%d templates=%u given=%u existing=%u failed=%u pending=%u failure=%u\n",GetTickCount(),event,type,
        current.templates,current.given,current.existing,current.failed,total-cursor,current.lastFailure);std::fclose(f);}
bool Collect(){
    cursor=total=0;std::uintptr_t top=0,pool=0,array=0;unsigned stride=0,capacity=0;
    if(!Read(GameAddress::At(executable,0x4BA0C0),top)||!top||!Read(top+0xC,pool)||!pool||!Read(pool+4,stride)||stride!=0x70||
       !Read(pool+8,capacity)||capacity>100000||!Read(pool+0xC,array)||!array)return false;
    bool seen[0x140]{};
    for(unsigned i=0;i<capacity;++i){std::uintptr_t object=0;int type=-1;unsigned source=0;
        if(!Read(array+i*stride+0x60,object)||!object)continue;
        if(TemplateType(object,type)){
            if(ItemPolicy::Firearm(type))continue;
        }else if(grantFirearms&&WeaponInstance(object,true)){
            // Global templates survive in scenes that never loaded their weapons.
            // Only queue a template backed by a real, currently loaded firearm.
            std::uint32_t templateRef=0;
            FirearmAssets loaded{};
            if(!Read(object+0x50,templateRef)||!templateRef||!TemplateType(resolve(templateRef),type)||
               !ItemPolicy::Firearm(type)||!ReadFirearmAssets(object,loaded))continue;
            source=reference(reinterpret_cast<void*>(object));if(!source||resolve(source)!=object)continue;
            object=resolve(templateRef);
        }else continue;
        if(type<0||type>=0x140||seen[type])continue;
        const unsigned ref=reference(reinterpret_cast<void*>(object));if(!ref||resolve(ref)!=object)continue;
        if(total==64)return false;seen[type]=true;queue[total++]={ref,object,type,source};
    }
    current.templates=total;return total!=0;
}
}
void Initialize(std::uintptr_t exe,const wchar_t* ini){
    if(executable)return;executable=exe;
    grantMelee=GetPrivateProfileIntW(L"Interaction",L"DebugMeleeInventory",0,ini)!=0;
    grantFirearms=GetPrivateProfileIntW(L"Interaction",L"DebugFirearmInventory",0,ini)!=0;
    current.enabled=grantMelee||grantFirearms;
    if(ini)logPath=RuntimePaths::TraceFromFile(ini,L"melee-inventory.log");
    current.ready=exe&&Prefix(0x114100,"8b15200882008b82b8000000")&&Prefix(0xE6FC0,"83ec08578bf98b4f04")&&
        Prefix(0xE5BC0,"a1c0a08b0085c07501cc51")&&Prefix(0x114C70,"568bf18b464c578b7c240c")&&
        Prefix(0x1C5400,"51558b6c240c5657558bf9")&&Prefix(0xE5D20,"568bf185f6743a")&&Prefix(0x2D1350,"8b442404898194000000c20400");
    resolve=reinterpret_cast<ResolveFn>(GameAddress::At(exe,0xE5BE0));reference=reinterpret_cast<RefFn>(GameAddress::At(exe,0xE5BC0));
    find=reinterpret_cast<FindFn>(GameAddress::At(exe,0xE6FC0));create=reinterpret_cast<CreateFn>(GameAddress::At(exe,0x114100));
    setState=reinterpret_cast<StateFn>(GameAddress::At(exe,0x114C70));add=reinterpret_cast<AddFn>(GameAddress::At(exe,0x1C5400));
    destroy=reinterpret_cast<DestroyFn>(GameAddress::At(exe,0xE5D20));setCount=reinterpret_cast<CountFn>(GameAddress::At(exe,0x2D1350));Publish();
}
void Tick(const InteractionGame::Context& context){
    if(!current.enabled||!current.ready||!context.gameThread||context.gameThread!=GetCurrentThreadId()||(thread&&thread!=context.gameThread))return;
    thread=context.gameThread;std::uintptr_t root=0;
    const bool down=(GetAsyncKeyState(VK_INSERT)&0x8000)!=0;DWORD focusPid=0;GetWindowThreadProcessId(GetForegroundWindow(),&focusPid);
    const bool request=down&&!keyDown&&focusPid==GetCurrentProcessId();keyDown=down;
    if(!context.gameplay||!context.supported||context.busy||!Scene(context,root)){readyAt=0;return;}
    if(player!=context.player||playerRef!=context.playerRef||scene!=root){
        player=context.player;playerRef=context.playerRef;scene=root;issued=false;readyAt=0;cursor=total=0;}
    const auto now=GetTickCount();if(!readyAt)readyAt=now;
    if(request||(!issued&&now-readyAt>=1000)){
        issued=true;if(!Collect()){cursor=total=0;++current.failed;Log("no-templates",-1);}else Log("requested",-1);
    }
    if(cursor<total){const auto item=queue[cursor];current.lastType=item.type;bool owned=false;int type=-1;
        if(resolve(item.ref)!=item.object||!TemplateType(item.object,type)||type!=item.type||!Owned(item.type,owned)){
            ++current.failed;++cursor;Log("invalid",item.type);}
        else if(owned){++current.existing;++cursor;Log("already-owned",item.type);}
        else {
            const bool ok=Grant(item,context);++cursor;
            if(ok){++current.given;Log("added-direct",item.type);}
            else if(current.lastFailure==7)Log("model-unavailable",item.type);
            else{++current.failed;Log("direct-add-failed",item.type);}
        }
    }
    Publish();
}
Stats Snapshot(){AcquireSRWLockShared(&lock);const auto out=published;ReleaseSRWLockShared(&lock);return out;}
}
