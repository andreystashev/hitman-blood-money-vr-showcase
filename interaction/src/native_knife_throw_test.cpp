#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "MinHook.h"
#include "native_knife_throw.hpp"
#include "item_policy.hpp"
#include "throw_witness_logic.hpp"

namespace {
void Require(bool ok,const char* text){if(!ok){std::fprintf(stderr,"FAIL: %s\n",text);std::exit(1);}}
template<class T>void Put(void* base,unsigned offset,const T& value){std::memcpy(static_cast<unsigned char*>(base)+offset,&value,sizeof(value));}
template<class T>T Get(const void* base,unsigned offset){T result{};std::memcpy(&result,static_cast<const unsigned char*>(base)+offset,sizeof(result));return result;}
void Pointer(void* base,unsigned offset,const void* value){Put(base,offset,reinterpret_cast<std::uintptr_t>(value));}
using Vec=std::array<float,3>;
unsigned char* image=nullptr;
std::array<unsigned char,0x400> item{},templ{},geometry{},controller{},other{};
std::array<unsigned char,0xFD4> player{};
std::array<unsigned char,0xA4C> data{};
std::array<unsigned char,0xBC> sys{};
std::array<unsigned char,0xBD> engine{};
std::array<unsigned char,8> root{};
std::array<unsigned char,0xB60> victim{},model{},observer{},unseen{};
std::array<unsigned char,0x300> victimAnimation{};std::array<unsigned char,4> victimLookup{};
std::array<unsigned char,0x30> victimBone{};unsigned recoveryPoseReads=0;
std::array<std::uintptr_t,0x3F4/4> victimTable{};
std::array<std::uintptr_t,0x3F4/4> heroTable{};unsigned heroEyeQueries=0;
std::array<std::uintptr_t,0x2B8/4> itemTable{},templateTable{},controllerTable{};
std::array<std::uintptr_t,0x268/4> rootTable{};
Vec world{10,100,30},endpoint{},observed{},impact{20,80,40};
unsigned creations=0,starts=0,collisions=0,stops=0,damage=0,notifications=0,rootWrites=0;
std::array<unsigned char,0x13A90> level{};
std::array<std::uintptr_t,46> levelTable{};
bool hit=false,closeContact=false,resolveItem=true,staleSurface=false;int category=8,itemType=0x28;
unsigned detachments=0;
std::array<unsigned char,0x80> watch{},watchBlock{},witness1{},witness2{};
std::array<std::uintptr_t,4> witnessTable{};
bool haveWatch=false,firstWitnessValid=true,changeSceneOnWitness=false;unsigned witnessEvents=0;
float basis[9]{1,0,0,0,1,0,0,0,1};
unsigned perceivedFlags=0;bool nativeSees=true;
unsigned nativeFlags=0x100u;
bool nativeThrowActive=false;
bool seeRelease=true,seeImpact=true,wall=false,dispatchHit=false,duplicateHit=false,changeSceneOnAttack=false;
unsigned attacks=0,originalHits=0;float capturedDistance=0;
bool physicalAssault=false;unsigned victimAttacks=0;
float expectedSourceX=0;
unsigned expectedDisguise=0;
bool exposeHuman=false,humanHitFilter=false;unsigned identityPackets=0;
std::array<unsigned char,0x38> scriptC{};
std::array<unsigned char,0x18> scheduled{};std::array<unsigned char,4> scriptPair{};
std::array<unsigned char,0x40> scriptContext{};
std::array<unsigned char,0x18> humanDescriptor{},civilianDescriptor{};
std::array<unsigned char,0x270> humanData{};
unsigned eventWeapon=10,eventSource=99,eventVictim=77,eventId=0x1234;
float heroX=0,victimX=200,fleeingForward=-1;bool victimFleeing=false;
std::array<unsigned char,0x80> observerGeom{},victimGeom{};
void* eyeObject=nullptr;
unsigned __fastcall ActorNative(void* object,void*,unsigned id,void*){
    Require(object==victim.data()&&id==eventId,"original live-hit ABI and dynamic ID preserved");++originalHits;return 123;
}
void __fastcall Attack(void* object,void*,unsigned event,void* packet,void* second){
    Require((object==observer.data()||(physicalAssault&&object==victim.data()))&&event==0x91F&&!second,"only exact eyewitness or direct victim receives interpreted attack");
    const auto& p=*static_cast<ThrowWitnessLogic::Perception*>(packet);
    Require(p.kind==1&&p.subject==99&&p.priority==4&&p.reason==7&&p.disguise==expectedDisguise&&p.seconds==5.f,"native interpreted packet layout, ordinary priority and source");
    Require(p.position[0]==expectedSourceX,"accusation uses the position actually seen, not a new hidden player location");
    Require(std::isfinite(p.distance)&&p.distance>0,"native observer distance");capturedDistance=p.distance;
    if(object==victim.data()){
        if(exposeHuman){
            ++identityPackets;
            const auto currentPriority=Get<unsigned>(humanData.data(),0x68);
            // Actual hit-state1002F7C1 uses strict >, dropping equal4. The
            // following ordinary state can accept the same known priority4.
            if(humanHitFilter&&p.priority<=currentPriority)return;
            std::memcpy(humanData.data()+0x50,&p,sizeof(p));
        }
        ++victimAttacks;
    }else ++attacks;
    if(changeSceneOnAttack)Pointer(engine.data(),0x90,other.data());
}
unsigned __fastcall Collect(void* manager,void*,void* subject,void** output,unsigned max){
    Require(manager==level.data()&&max==64,"bounded native visibility cache ABI");
    Require(subject==player.data(),"living victims need not be sight subjects: native collector only queried for source");
    if(!seeRelease)return 0;
    output[0]=observer.data();output[1]=victim.data();return 2;
}
void __fastcall Eye(void* object,void*,float* point){Require(object==observer.data()||object==victim.data(),"base eye getter is only used on NPCs");eyeObject=object;point[0]=object==victim.data()&&victimFleeing?victimX:-100;point[1]=180;point[2]=0;}
void __fastcall HeroEye(void* object,void*,float* point){Require(object==player.data(),"hero virtual sight-point getter");++heroEyeQueries;point[0]=heroX;point[1]=180;point[2]=0;}
void __fastcall View(void* object,void*,float* eye,float* forward){
    Eye(object,nullptr,eye);forward[0]=object==victim.data()&&victimFleeing?fleeingForward:seeImpact?1.f:-1.f;forward[1]=0;forward[2]=0;
}
void __fastcall Flags(void* object,void*,unsigned set,unsigned clear){const auto old=Get<unsigned>(object,0x3C);Put(object,0x3C,(old|set)&~clear);}
bool __fastcall Cast(void* object,void*,void* ray,int type,int mask,int skip,bool a,bool b){
    Require(object==root.data()&&type==0&&mask==0x10&&skip==-1&&a&&b,"same vision mask as native sight, not physical item/actor mask2");
    const auto* eyeGeom=eyeObject==observer.data()?observerGeom.data():victimGeom.data();
    Require((Get<unsigned>(eyeGeom,0x3C)&2)&&(Get<unsigned>(geometry.data(),0x3C)&2),"native vision never disables actor/item physical geometry");
    Put(ray,0x24,wall?.4f:1.f);return wall;
}
bool __fastcall NativeThrowing(void* hero,void*){Require(hero==player.data(),"script getter forwards actual hero to native predicate");return nativeThrowActive;}
void __fastcall FlagsNative(void* hero,void*){
    if(hero==player.data())Put(hero,0xB80,nativeFlags);
}
void __fastcall PerceiveNative(void* observer,void*,unsigned event,void* packet){
    Require(observer==victim.data()||observer==other.data(),"observer ABI preserved");Require(event==0x808,"native perception event forwarded unchanged");
    perceivedFlags=Get<unsigned>(player.data(),0xB80);
    if(nativeSees&&Get<unsigned>(packet,0)==99)Put(packet,8,perceivedFlags);
}
void* __cdecl Resolve(unsigned ref){return ref==10?(resolveItem?item.data():nullptr):ref==99?player.data():ref==88?other.data():ref==77?victim.data():
    ref==78?observer.data():ref==79?unseen.data():ref==41?(firstWitnessValid?witness1.data():nullptr):ref==42?witness2.data():nullptr;}
void* __fastcall FindWatch(void* object,void*,const char* name){
    if(object==victim.data()){Require(std::strcmp(name,"ScriptC")==0,"read-only existing ScriptC lookup");return exposeHuman?scriptC.data():nullptr;}
    Require(object==item.data()&&std::strcmp(name,"ItemWatch")==0,"native ItemWatch lookup");return haveWatch?watch.data():nullptr;
}
void __cdecl Witness(void* object,unsigned msg,void* params,unsigned recipient){
    auto* value=static_cast<unsigned*>(params);
    Require((object==witness1.data()&&recipient==41)||(object==witness2.data()&&recipient==42),"exact captured native watcher identity");
    Require(msg==0x823&&value[0]==10&&value[1]==1,"original ItemWatch thrown event payload");++witnessEvents;
    if(changeSceneOnWitness)Pointer(engine.data(),0x90,other.data());
}
int __cdecl ItemType(void* object){Require(object==item.data(),"native type dispatcher receives released object");return itemType;}
unsigned __fastcall Ref(void* object,void*){
    Require(object==victim.data()||object==observer.data()||object==unseen.data()||object==other.data(),"native reference receiver");
    return object==victim.data()?77:object==observer.data()?78:object==other.data()?88:79;
}
void __fastcall GetRoot(void* object,void*,float* mat,float* pos){Require(object==item.data(),"hammer root getter ABI");std::memcpy(mat,basis,36);std::memcpy(pos,world.data(),12);}
void __fastcall AttachedRoot(void* object,void*,float* mat,float* pos){
    Require(object==item.data(),"embedded root getter uses exact item");++recoveryPoseReads;
    std::memcpy(mat,basis,36);pos[0]=130;pos[1]=85;pos[2]=45;
}
void __fastcall AttachmentRoot(void* actor,void*,void* child,float* mat,float* pos){
    Require(actor==victim.data()&&child==geometry.data(),"exact corpse attachment pose does not resolve cleared item ownership");
    AttachedRoot(item.data(),nullptr,mat,pos);
}
void __fastcall AttachmentWorld(void* actor,void*,float*,float*){Require(actor==victim.data(),"attachment world transform belongs to victim");}
void __fastcall SetRoot(void* object,void*,const float* mat,const float* pos){Require(object==item.data(),"root setter ABI");++rootWrites;std::memcpy(basis,mat,36);std::memcpy(world.data(),pos,12);}
bool __fastcall Attach(void* object,void*,void* child,unsigned bone,const float*,const float*){
    Require(object==model.data()&&child==geometry.data(),"native embedding thunk passes actor model and exact locator");
    Put(model.data(),0x14,2u);Put(model.data(),0x18,10u);Put(model.data(),0x1C,bone);
    Put(model.data(),0x50,20u);Put(model.data(),0x54,7u);
    Put(geometry.data(),0x3C,0x200000u);return true;
}
void __fastcall Detach(void* object,void*,void* child,unsigned bone){
    Require(object==victim.data()&&child==geometry.data()&&bone==5,"extraction calls native actor detach with original bone");
    Put(model.data(),0x18,20u);Put(model.data(),0x1C,7u);Put(model.data(),0x14,1u);++detachments;
}
void __fastcall Attached(void* object,void*,bool value){Require(object==geometry.data()&&!value,"native attached flag is cleared on extraction");Put(geometry.data(),0x3C,0u);}
void __fastcall Display(void* object,void*,bool value){Require(object==item.data()&&!value,"extraction calls Hide(false), not Hide(true)");
    auto flags=Get<unsigned>(geometry.data(),0x3C);Put(geometry.data(),0x3C,value?(flags|0x800u):(flags&~0x800u));}
void __fastcall Unowner(void* object,void*,unsigned owner,void* group,bool a,bool b){
    Require(object==item.data()&&!owner&&group==root.data()&&!a&&!b,"embedded extraction clears only native victim ownership");
    Put(object,0x58,0u);
}
bool __fastcall WorldState(void* object,void*,int state,void* com){Require(object==item.data()&&state==1&&!com,"detached knife restores native world state");Put(object,0x4C,1u);return true;}
void* __fastcall Template(void* object,void*){Require(object==item.data(),"template belongs to actual knife");return templ.data();}
int __fastcall Category(void* object,void*){Require(object==templ.data(),"native category template ABI");return category;}
void __fastcall GetPos(void* object,void*,float* out){Require(object==item.data()||object==player.data()||object==observer.data()||(physicalAssault&&object==victim.data()),"native world-position receiver");
    if(object==item.data())std::memcpy(out,world.data(),12);else {out[0]=object==player.data()?heroX:object==victim.data()?victimX:200.f;out[1]=0;out[2]=0;}}
void __fastcall SetPos(void* object,void*,const float* point){Require(object==geometry.data(),"original position wrapper receives BaseGeom");std::memcpy(world.data(),point,12);}
void* __fastcall Create(void* object,void*,const char* name){
    Require(object==item.data()&&std::strcmp(name,"ZGEOM_KnifeThrower")==0,"stock knife component factory ABI");
    ++creations;Put(controller.data(),0x21,static_cast<unsigned char>(5));Pointer(controller.data(),0,controllerTable.data());Pointer(controller.data(),0x24,item.data());
    return controller.data();
}
void __fastcall Start(void* control,void*,const float* point){
    Require(control==controller.data()&&std::isfinite(point[0]),"stock knife initialization ABI");++starts;
    Put(controller.data(),0x60,static_cast<unsigned char>(6));
}
void __fastcall Stop(void* control,void*){Require(control==controller.data(),"only exact VR-created knife controller retired");++stops;Pointer(controller.data(),0,nullptr);}
void __fastcall Notify(void* control,void*,void* object){Require(control==level.data()&&object==item.data(),"native mission throw notification retains exact released item");++notifications;}
void __fastcall After(void* control,void*){
    Require(control==controller.data()||control==other.data(),"native update thiscall preserved");
    observed=endpoint;++collisions;
    Require(world==observed,"native collision endpoint and rendered item position remain identical");
    if(staleSurface){
        using Settle=void(__cdecl*)(void*,const float*);
        constexpr float farAway[]{10,100,30};
        reinterpret_cast<Settle>(image + 0x1BFA2E - 13)(item.data(),farAway);
        Require(world[0]>=2100&&world[2]==-900,"surface settling cannot send the rethrown knife back to its old room");
    }
    if(closeContact){
        // The actor is within the first horizontal sweep. Native impact can
        // already change rotation when ownership and the controller still exist.
        Require(world[0]>20&&world[1]>99&&world[2]==30,"first blade sweep reaches the nearby actor at release height");
        ++damage;
        basis[0]=-1;
        basis[8]=-1;
        return;
    }
    if(hit){
        ++damage;
        if(dispatchHit){
            std::array<unsigned char,0x68> coli{};Put(coli.data(),0x3C,eventVictim);std::memcpy(coli.data()+0x18,impact.data(),12);
            unsigned packet[]{reinterpret_cast<unsigned>(coli.data()),0,eventWeapon,eventSource};
            using Event=unsigned(__thiscall*)(void*,unsigned,void*);
            auto send=reinterpret_cast<Event>(image+0x23EFA0);
            Require(send(victim.data(),eventId,packet)==123,"eyewitness hook retains original return");
            if(duplicateHit)send(victim.data(),eventId,packet);
        }
        // Native impact relocation uses another return address. It must retain
        // its collision snap rather than being replaced by the flight endpoint.
        reinterpret_cast<void(__thiscall*)(void*,const float*)>(image+0xE6910)(item.data(),impact.data());
        if(ItemPolicy::Piercing(itemType))reinterpret_cast<bool(__thiscall*)(void*,void*,unsigned,const float*,const float*)>(image+0x116510)(victim.data(),geometry.data(),5,basis,impact.data());
        Pointer(controller.data(),0,nullptr);
    }
}
void Prefix(unsigned rva,const char* hex){for(unsigned i=0;hex[2*i];++i){auto d=[](char c){return c<='9'?c-'0':c-'a'+10;};image[rva+i]=static_cast<unsigned char>(d(hex[2*i])*16+d(hex[2*i+1]));}}
void Jump(unsigned rva,const void* target){image[rva]=0xB8;Pointer(image,rva+1,target);image[rva+5]=0xFF;image[rva+6]=0xE0;}
void Prepare(){
    image=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));Require(image,"synthetic x86 EXE");
    Prefix(0x23EFA0,"81ecbc000000538b9c24c4000000558bac24cc000000");
    Prefix(0x238650,"578bf98b47048b483cf6c510");
    Prefix(0x10BBB0,"83ec2453568bf18b46048b483cf6c510");
    Prefix(0xFD330,"8b41048b503cc1ea0a");Prefix(0x33FC0,"8b54240483ec185556");
    Prefix(0x12DA50,"8b4424045657508bf133ffe8");
    Prefix(0x1BED90,"b810cb0000e8869816005355568bf18b4624");
    Prefix(0xE6910,"8b4904e9f8bbf4ff");Prefix(0x1BEC60,"83ec305355568bf18b462485c057");
    Prefix(0xE8B60,"56578bf9e8878affff8b4c240c518bc8");Prefix(0xE10A0,"568bf18a46213c0557bf060000007307");
    Prefix(0x1DC060,"83ec14558be9568d7530");
    Prefix(0x149B90,"83ec0c568b7424148b4608");
    Prefix(0x24D190,"568b74240856e8d5e2ffff83c40485c0");
    Prefix(0x116510,"8b8984000000e98591f5ff");Prefix(0x116520,"8b8984000000e98592f5ff");
    Prefix(0x116540,"8b4424048b54240c518b898400000050");Prefix(0xE6970,"8b4904e998cbf4ff");
    Prefix(0x34640,"8a44240484c0740f6a006800002000e8");Prefix(0x6F7B0,"5153c744240400000000a1c0a08b0085");
    Prefix(0xE5BC0,"a1c0a08b0085c07501cc51");Prefix(0xE6990,"8b4904e9a8cbf4ff");
    Prefix(0xEA7F0,"e9abc1ffff");Prefix(0xE69C0,"8b4904e9b8dbf4ff");
    Prefix(0x1113E0,"83ec08538b5c2410568bf18b46583bc3");
    Prefix(0x114000,"64a1000000006aff683bfe720050");Prefix(0x114C70,"568bf18b464c578b7c240c3bf8");
    Prefix(0x238E50,"568bf18b06ff901806000084c0");
    Prefix(0x2A8DA0,"a1");Pointer(image,0x2A8DA1,image+0x42083C);
    Prefix(0x2A8DA5,"8b88400a0000e9404ef4ff");Pointer(image,0x3F3228,image+0x2A8DA0);
    Prefix(0x1EDBF0,"8b01ff90940300003d040000100f94c0c3");
    Prefix(0x1F7D70,"83ec18568bf18b0657c7867c0b000000000010");
    Prefix(0x2052B3,"8b8e840b0000338e7c0b0000750e8b96880b00003396800b00007407");
    Prefix(0x1EB8E0,"83ec0ca13c088200568bf1");
    Prefix(0x238F34,"8b877c0b00008945048b8f800b0000894d08");
    Prefix(0x1F7FDA,"ff90940300003d04000010750a818e800b000000000004");
    Prefix(0x206690,"8bc1c700f4157900c7400404000010");
    // Synthetic __chkstk owns the same stack allocation as the original prolog.
    Prefix(0x328620,"3d00100000730ef7d803c483c0048500948b0050c3518d4c240881e9001000002d0010000085013d0010000073ec2bc88bc485018be18b088b400450c3");
    unsigned cursor=0x1BEDA2;image[cursor++]=0x57;image[cursor++]=0xE9;
    Put(image,cursor,std::int32_t(0x1BEE40-(cursor+4)));
    // Preserve the verified FF92+98 instruction and return address 5BEE5A.
    Prefix(0x1BEE40,"8b4e24");image[0x1BEE43]=0x68;Pointer(image,0x1BEE44,endpoint.data());
    Prefix(0x1BEE48,"8b11");std::memset(image+0x1BEE4A,0x90,10);
    Prefix(0x1BEE54,"ff92980000008bce");image[0x1BEE5C]=0xB8;Pointer(image,0x1BEE5D,reinterpret_cast<void*>(&After));
    constexpr unsigned settleReturn=0x1BFA2E;
    Prefix(settleReturn-13,"8b4c2404ff742408e8");
    Put(image,settleReturn-4,static_cast<std::uint32_t>(0xE6910)-settleReturn);image[settleReturn]=0xC3;
    Prefix(0x1BEE61,"ffd05f5e5d5b81c410cb0000c3");
    // Original position wrapper is an eight-byte tail thunk to BaseGeom.
    Jump(0x32510,reinterpret_cast<void*>(&SetPos));
    Pointer(image,0x42083C,data.data());Pointer(image,0x420820,sys.data());
    Pointer(data.data(),0xA40,player.data());Pointer(sys.data(),0xB8,engine.data());Pointer(engine.data(),0x90,root.data());
    Pointer(player.data(),0,heroTable.data());heroTable[0x3F0/4]=reinterpret_cast<std::uintptr_t>(image+0x1F3970);
    Pointer(data.data(),0xA48,level.data());Pointer(level.data(),0,levelTable.data());
    levelTable[0xB4/4]=reinterpret_cast<std::uintptr_t>(image+0x1DC080);
    Jump(0x1DC080,reinterpret_cast<void*>(&Notify));
    Put(sys.data(),0x50,.02f);Pointer(item.data(),4,geometry.data());Pointer(item.data(),0,itemTable.data());Pointer(templ.data(),0,templateTable.data());
    Put(item.data(),0x4C,1u);Put(item.data(),0x50,123u);
    Pointer(victim.data(),0,victimTable.data());Pointer(victim.data(),0x84,model.data());victimTable[0x250/4]=reinterpret_cast<std::uintptr_t>(image+0x116520);
    itemTable[0x98/4]=reinterpret_cast<std::uintptr_t>(image+0xE6910);itemTable[0x108/4]=reinterpret_cast<std::uintptr_t>(image+0xE8B60);
    itemTable[0x274/4]=reinterpret_cast<std::uintptr_t>(image+0x10F060);templateTable[0x2B4/4]=reinterpret_cast<std::uintptr_t>(image+0x24A900);
    controllerTable[0x6C/4]=reinterpret_cast<std::uintptr_t>(image+0x1BED90);controllerTable[0x80/4]=reinterpret_cast<std::uintptr_t>(image+0xE10A0);
    Pointer(root.data(),0,rootTable.data());rootTable[0x264/4]=reinterpret_cast<std::uintptr_t>(image+0xFD330);
    Pointer(image,0x59CE64,level.data());Put(image,0x5B1270,0x1234u);Put(sys.data(),0x48,5000u);
    Put(level.data(),0x40,1u);Put(level.data(),0x30,1.f);Pointer(level.data(),0x4080,observer.data());
    Put(level.data(),0x408C,3000.f);Put(level.data(),0x4090,.5f);Put(level.data(),0x4094,0.f);
    victimTable[0x164/4]=reinterpret_cast<std::uintptr_t>(image+0x23EFA0);
    victimTable[0x3F0/4]=reinterpret_cast<std::uintptr_t>(image+0x238650);
    victimTable[0x3EC/4]=reinterpret_cast<std::uintptr_t>(image+0x10BBB0);
    victimTable[0x120/4]=reinterpret_cast<std::uintptr_t>(image+0xE7770);
    victimTable[0x100/4]=reinterpret_cast<std::uintptr_t>(image+0xE6FC0);
    Pointer(scriptC.data(),0x24,victim.data());Pointer(scriptC.data(),0x28,scheduled.data());
    Pointer(scheduled.data(),0x10,scriptPair.data());Pointer(scriptPair.data(),0,scriptContext.data());
    Pointer(scriptContext.data(),0,humanData.data());Pointer(scriptContext.data(),4,civilianDescriptor.data());Put(scriptContext.data(),8,77u);
    Pointer(civilianDescriptor.data(),0,"Alllevels_Civilian");Put(civilianDescriptor.data(),4,0x290u);Pointer(civilianDescriptor.data(),0x10,humanDescriptor.data());
    Pointer(humanDescriptor.data(),0,"Alllevels_Human");Put(humanDescriptor.data(),4,0x270u);
    Pointer(observer.data(),0,victimTable.data());Pointer(observer.data(),4,observerGeom.data());Pointer(victim.data(),4,victimGeom.data());
    for(auto* npc:{victim.data(),observer.data()}){Put(npc,0x928,100.f);Put(npc,0x5E2,static_cast<unsigned char>(1));}
    NativeKnifeThrow::ConfigureWitnesses(false);
    Require(MH_Initialize()==MH_OK,"initialize hooks");
    image[0x1BEE54]=0x90;Require(!NativeKnifeThrow::Install(reinterpret_cast<std::uintptr_t>(image)),"modified native collision callsite rejects adapter");
    image[0x1BEE54]=0xFF;Require(NativeKnifeThrow::Install(reinterpret_cast<std::uintptr_t>(image)),"install verified native update and position hooks");
    Prefix(0x23EFA6,"81c4bc000000");Jump(0x23EFAC,reinterpret_cast<void*>(&ActorNative));
    Jump(0x12DA50,reinterpret_cast<void*>(&Collect));Jump(0x238650,reinterpret_cast<void*>(&Eye));
    Jump(0x1F3970,reinterpret_cast<void*>(&HeroEye));
    Jump(0x10BBB0,reinterpret_cast<void*>(&View));
    Jump(0x33FC0,reinterpret_cast<void*>(&Flags));Jump(0xFD330,reinterpret_cast<void*>(&Cast));Jump(0xE7770,reinterpret_cast<void*>(&Attack));
    // Balance the first five real bytes relocated by MinHook before the stub.
    image[0x238E55]=0x5E;Jump(0x238E56,reinterpret_cast<void*>(&PerceiveNative));
    // BuildFlags first six bytes save ESI and allocate 18h stack bytes.
    Prefix(0x1F7D76,"5e83c418");Jump(0x1F7D7A,reinterpret_cast<void*>(&FlagsNative));
    Jump(0x1EDBF0,reinterpret_cast<void*>(&NativeThrowing));
    Jump(0xE5BE0,reinterpret_cast<void*>(&Resolve));Jump(0x10F060,reinterpret_cast<void*>(&Template));Jump(0x24A900,reinterpret_cast<void*>(&Category));
    Jump(0xE68E0,reinterpret_cast<void*>(&GetPos));Jump(0xE8B60,reinterpret_cast<void*>(&Create));Jump(0x1BEC60,reinterpret_cast<void*>(&Start));Jump(0xE10A0,reinterpret_cast<void*>(&Stop));
    Jump(0x24D190,reinterpret_cast<void*>(&ItemType));Jump(0xE5BC0,reinterpret_cast<void*>(&Ref));
    Jump(0x6F6A0,reinterpret_cast<void*>(&Attach));Jump(0x116520,reinterpret_cast<void*>(&Detach));
    Jump(0x34640,reinterpret_cast<void*>(&Attached));Jump(0xE69C0,reinterpret_cast<void*>(&Display));
    Jump(0x1113E0,reinterpret_cast<void*>(&Unowner));itemTable[0x27C/4]=reinterpret_cast<std::uintptr_t>(image+0x1113E0);
    Jump(0x114C70,reinterpret_cast<void*>(&WorldState));itemTable[0x25C/4]=reinterpret_cast<std::uintptr_t>(image+0x114C70);
    Jump(0xE6990,reinterpret_cast<void*>(&GetRoot));Jump(0xEA7F0,reinterpret_cast<void*>(&SetRoot));
    Jump(0xE6FC0,reinterpret_cast<void*>(&FindWatch));Jump(0x149B90,reinterpret_cast<void*>(&Witness));
    FlushInstructionCache(GetCurrentProcess(),image,0x5C0000);
}
void Tick(void* control){endpoint={999,999,999};reinterpret_cast<void(__thiscall*)(void*)>(image+0x1BED90)(control);}
bool Near(float a,float b){return std::fabs(a-b)<.001f;}
}
int main(){

    Prepare();const auto object=reinterpret_cast<std::uintptr_t>(item.data()),actor=reinterpret_cast<std::uintptr_t>(player.data());
    const float velocity[]{100,200,300};
    auto query=[&](){return reinterpret_cast<bool(__cdecl*)()>(image+0x2A8DA0)();};
    Require(!query(),"script throwing query stays native false without physical release");
    nativeThrowActive=true;Require(query(),"real native throw stays true without a physical receipt");nativeThrowActive=false;
    itemType=2;category=2;Require(!NativeKnifeThrow::Eligible(object)&&!NativeKnifeThrow::Begin(object,10,actor,99,velocity,500)&&!creations,"guns never become native knife projectiles");
    for(int type:{0x28,0x29,0x2A,0x2B,0x3C,0xBC,0xC8,0xEA,0xEB,0x13F,0xC9,0x13C}){
        itemType=type;Require(NativeKnifeThrow::Eligible(object),"verified blades, screwdrivers and both hammers take native impact path even without knife category");
    }
    for(int type:{2,8,9,0x26,0x12C}){itemType=type;category=8;Require(!NativeKnifeThrow::Eligible(object),"guns, mines, essential tools and coins do not acquire melee damage");}
    itemType=0x28;category=8;Require(NativeKnifeThrow::Eligible(object)&&NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"VR release initializes stock knife projectile with source actor");
    Require(creations==1&&starts==1&&notifications==1&&Get<unsigned>(controller.data(),0x3C)==99,"native hit attribution and mission notification retain releasing player and item references");
    Require(NativeKnifeThrow::InFlight(10,object)&&!NativeKnifeThrow::InFlight(11,object),"only exact VR-created flying instance can be caught without a stock pickup action");
    Tick(controller.data());Require(Near(world[0],12)&&Near(world[1],103.9f)&&Near(world[2],36)&&observed==world,"native collision receives measured VR velocity and gravity instead of stock camera trajectory");
    Tick(controller.data());Require(Near(world[0],14)&&Near(world[1],107.6f)&&Near(world[2],42),"successive updates integrate gravity without teleporting to native parabola");
    const auto before=world;Put(engine.data(),0xBC,static_cast<unsigned char>(1));Tick(controller.data());Require(world==before&&collisions==2,"paused engine does not integrate or hit targets");
    Put(engine.data(),0xBC,static_cast<unsigned char>(0));hit=true;Tick(controller.data());Require(damage==1&&world==impact,"native damage callback and impact embedding snap remain intact");
    Put(sys.data(),0x50,10.f);
    unsigned refs[2]{0,999};Require(!NativeKnifeThrow::InFlight(10,object)&&NativeKnifeThrow::Recoverable(10,object)&&NativeKnifeThrow::RecoveryRefs(refs,1)==1&&refs[0]==10&&refs[1]==999,"embedded receipt survives impact and long elapsed time; query respects buffer capacity");
    float recoveryBasis[9]{},recoveryPosition[3]{};
    Require(!NativeKnifeThrow::ReadRecoveryPose(10,object,recoveryBasis,recoveryPosition)&&!recoveryPoseReads,
        "missing animated model lookup defers embedded pose instead of native conversion during loading");
    Pointer(victim.data(),0x6C,victimAnimation.data());Pointer(victimAnimation.data(),0xC,victimLookup.data());
    Pointer(victimAnimation.data(),0x294,victimBone.data());Put(victimAnimation.data(),0x1FC,1u);
    Jump(0x111220,reinterpret_cast<void*>(&AttachedRoot));itemTable[0x254/4]=reinterpret_cast<std::uintptr_t>(image+0x111220);
    Jump(0x116540,reinterpret_cast<void*>(&AttachmentRoot));Jump(0xE6970,reinterpret_cast<void*>(&AttachmentWorld));victimTable[0x260/4]=reinterpret_cast<std::uintptr_t>(image+0x116540);
    Require(NativeKnifeThrow::ReadRecoveryPose(10,object,recoveryBasis,recoveryPosition)&&recoveryPoseReads==1&&
        recoveryPosition[0]==130&&recoveryPosition[1]==85&&recoveryPosition[2]==45&&world==impact,
        "embedded recovery follows corpse attachment without moving stale standalone root");
    Put(model.data(),0x1C,6u);Require(!NativeKnifeThrow::PreparePickup(10,object)&&!detachments,"changed bone attachment cannot detach unrelated geometry");
    Pointer(victim.data(),0x84,other.data());Require(!NativeKnifeThrow::PreparePickup(10,object)&&!detachments,"replaced actor model cannot receive native detach");Pointer(victim.data(),0x84,model.data());
    Put(model.data(),0x1C,5u);Put(item.data(),0x58,77u);Put(item.data(),0x4C,2u);
    Require(NativeKnifeThrow::Recoverable(10,object),"victim-owned embedded blade stays recoverable after native living hit");
    Require(NativeKnifeThrow::PreparePickup(10,object)&&detachments==1&&!Get<unsigned>(item.data(),0x58)&&Get<unsigned>(geometry.data(),0x3C)==0&&Get<unsigned>(model.data(),0x18)==20,"grip removes only thrown blade from hit model and restores visibility");
    Require(NativeKnifeThrow::PreparePickup(10,object)&&detachments==1,"repeated pickup preparation cannot detach twice");
    Put(sys.data(),0x50,.02f);
    hit=false;Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"next release can reuse retired projectile slot");
    Put(item.data(),0x58,99u);Tick(controller.data());Require(stops==1&&collisions==3&&world==impact,"button or grip pickup retires exact projectile before moving held knife");
    Put(item.data(),0x58,0u);Pointer(other.data(),0,controllerTable.data());Pointer(other.data(),0x24,item.data());
    Tick(other.data());Require(observed==Vec{999,999,999},"unrelated native and NPC projectiles keep original trajectory");
    const float bad[]{NAN,0,1};Require(!NativeKnifeThrow::Begin(object,10,actor,99,bad,500)&&creations==2,"nonfinite release never enters native factory");
    const auto stats=NativeKnifeThrow::Snapshot();Require(stats.started==2&&stats.updates==3&&stats.caught==1,"native flight diagnostics count accepted paths");
    Require(!NativeKnifeThrow::Recoverable(10,object),"player ownership consumes old recovery receipt");
    // Both blunt variants reuse native impact without being embedded.
    for(int type:{0xC9,0x13C}){
        itemType=type;category=7;std::memcpy(basis,std::array<float,9>{1,0,0,0,1,0,0,0,1}.data(),36);
        Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500)&&Get<unsigned char>(controller.data(),0x60)==3&&basis[5]==-1&&basis[7]==1,"hammer uses stock geometry rotation and spin axis");
        const auto oldDamage=damage;hit=true;Tick(controller.data());hit=false;
        Require(damage==oldDamage+1&&Get<unsigned>(geometry.data(),0x3C)==0&&NativeKnifeThrow::PreparePickup(10,object)&&detachments==1,"blunt native impact applies damage and stays recoverable without embedding");
    }
    resolveItem=false;Require(!NativeKnifeThrow::Recoverable(10,object),"deleted/reference-reused item invalidates durable receipt");resolveItem=true;
    Require(!NativeKnifeThrow::Recoverable(10,object),"restoring resolver cannot resurrect invalidated receipt");
    itemType=0xEB;category=8;Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"screwdriver can start native piercing flight");
    Require(NativeKnifeThrow::PreparePickup(10,object)&&stops==2,"grip retires active projectile before inventory attachment");
    Pointer(engine.data(),0x90,other.data());Require(!NativeKnifeThrow::Recoverable(10,object),"scene change rejects extraction before a native mutation");Pointer(engine.data(),0x90,root.data());
    Require(!NativeKnifeThrow::Recoverable(10,object),"returning scene pointers do not resurrect invalid receipts");
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"another release records exact instance");
    NativeKnifeThrow::ResetRecovery();Require(!NativeKnifeThrow::Recoverable(10,object),"level lifecycle reset drops recovery history");
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"release can be recorded after reset");
    Put(item.data(),0x50,124u);Require(!NativeKnifeThrow::Recoverable(10,object),"replacement template invalidates receipt even with same reference and address");
    Put(item.data(),0x50,123u);Require(!NativeKnifeThrow::Recoverable(10,object),"restored template cannot resurrect old receipt");
    const float rethrow[]{500,0,0};hit=false;Put(geometry.data(),0x3C,0u);
    const auto oldWorld=world;
    const float newRoom[]{2100,180,-900};
    Require(NativeKnifeThrow::Begin(object,10,actor,99,rethrow,500,newRoom),"same component address can be recycled for a release in another room");
    world=oldWorld; // A stale native locator update arrives before the new controller's tick.
    Tick(controller.data());
    Require(Near(world[0],newRoom[0]+10)&&Near(world[2],newRoom[2]),"rethrow follows the current hand and ignores the old impact position");
    staleSurface=true;Tick(controller.data());staleSurface=false;
    // Living victims may attach after the projectile update has returned.
    itemType=0xEB;Put(item.data(),0x58,0u);Put(geometry.data(),0x3C,0u);hit=false;
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"deferred living hit starts exact receipt");
    Pointer(controller.data(),0,nullptr);
    reinterpret_cast<bool(__thiscall*)(void*,void*,unsigned,const float*,const float*)>(image+0x116510)(victim.data(),geometry.data(),5,basis,impact.data());
    Require(NativeKnifeThrow::Snapshot().deferredAttachments>=1&&NativeKnifeThrow::PreparePickup(10,object),"living victim deferred attachment remains extractable");
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"living hit keeps a still-active native projectile");
    reinterpret_cast<bool(__thiscall*)(void*,void*,unsigned,const float*,const float*)>(image+0x116510)(victim.data(),geometry.data(),5,basis,impact.data());
    Put(item.data(),0x58,77u);Put(item.data(),0x4C,2u);Tick(controller.data());
    Require(NativeKnifeThrow::Recoverable(10,object),"NPC ownership stops flight without consuming embedded recovery receipt");
    Put(item.data(),0x58,0u);
    Require(NativeKnifeThrow::Recoverable(10,object),"dead victim may clear item owner while keeping its state2 attachment");
    Require(NativeKnifeThrow::PreparePickup(10,object),"embedded living-to-dead blade remains extractable after projectile update");
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"ownership-before-attachment living hit");
    Put(item.data(),0x58,77u);Put(item.data(),0x4C,2u);Put(model.data(),0x14,0u);
    NativeKnifeThrow::RecoveryRefs(refs,1);Tick(controller.data());
    reinterpret_cast<bool(__thiscall*)(void*,void*,unsigned,const float*,const float*)>(image+0x116510)(victim.data(),geometry.data(),5,basis,impact.data());
    Put(item.data(),0x58,0u);
    Require(NativeKnifeThrow::ReadRecoveryPose(10,object,recoveryBasis,recoveryPosition)&&recoveryPosition[0]==130,
        "delayed fatal hit survives both cleanup passes and uses victim pose after ownership is cleared");
    Require(NativeKnifeThrow::PreparePickup(10,object),"delayed fatal hit knife can be extracted");
    // A script may attach through another path: locate only this exact REF.
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"fallback attachment receipt");
    Attach(model.data(),nullptr,geometry.data(),5,basis,impact.data());
    Put(data.data(),8,1u);Pointer(data.data(),0xC,victim.data());
    Require(NativeKnifeThrow::PreparePickup(10,object)&&NativeKnifeThrow::Snapshot().recoveredAttachments==1,"exact scene attachment fallback handles scripted living-hit route");
    // Keep native subscribers even when ownership cleanup removes ItemWatch.
    itemTable[0x100/4]=reinterpret_cast<std::uintptr_t>(image+0xE6FC0);haveWatch=true;
    Pointer(watch.data(),0x24,item.data());Pointer(watch.data(),0x34,watchBlock.data());Pointer(watch.data(),0x38,watchBlock.data());
    Put(watch.data(),0x3C,8);Put(watch.data(),0x40,8);Put(watch.data(),0x44,3);Put(watch.data(),0x48,1);
    Put(watchBlock.data(),8,3);Put(watchBlock.data(),0x10,41u);Put(watchBlock.data(),0x14,42u);Put(watchBlock.data(),0x18,41u);
    Pointer(witness1.data(),0,witnessTable.data());Pointer(witness2.data(),0,witnessTable.data());
    Put(item.data(),0x58,99u);NativeKnifeThrow::PrepareRelease(object,10,actor,99);
    Require(NativeKnifeThrow::Snapshot().lastWatcherCount==2,"snapshot native subscribers deduplicates script refs");
    Put(item.data(),0x58,0u);haveWatch=false;
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500)&&witnessEvents==2,"original throw events survive ItemWatch removal by Drop");
    haveWatch=true;Put(item.data(),0x58,99u);NativeKnifeThrow::PrepareRelease(object,10,actor,99);Put(item.data(),0x58,0u);
    firstWitnessValid=false;haveWatch=false;
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500)&&witnessEvents==3,"deleted subscriber is skipped before native script send");
    firstWitnessValid=true;haveWatch=true;Put(item.data(),0x58,99u);NativeKnifeThrow::PrepareRelease(object,10,actor,99);
    Put(item.data(),0x58,0u);haveWatch=false;changeSceneOnWitness=true;
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500)&&witnessEvents==4,"scene transition in first callback prevents remaining notifications");
    Pointer(engine.data(),0x90,root.data());changeSceneOnWitness=false;
    Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"fresh physical throw opens perception window");
    Require(!query(),"physical release no longer fakes native scripted throw state");
    reinterpret_cast<void(__thiscall*)(void*)>(image+0x1F7D70)(player.data());
    Require(Get<unsigned>(player.data(),0xB80)==nativeFlags,"original rebuild owns flags");
    nativeThrowActive=true;Require(query(),"original native throw predicate preserved");nativeThrowActive=false;
    Require(NativeKnifeThrow::Snapshot().throwQueryPhysical==0,"obsolete throw-state injection disabled");
    // NEW feature: two independent observations plus a verified live hit.
    haveWatch=false;dispatchHit=true;hit=true;itemType=0xC9;category=7;
    NativeKnifeThrow::ConfigureWitnesses(true);
    auto release=[&](){
        Put(item.data(),0x58,0u);Put(geometry.data(),0x3C,0x102u);Put(observerGeom.data(),0x3C,0x202u);Put(victimGeom.data(),0x3C,0x402u);
        Require(NativeKnifeThrow::Begin(object,10,actor,99,velocity,500),"eyewitness release");
    };
    release();heroX=500;Tick(controller.data());heroX=0;
    Require(attacks==1&&capturedDistance==200.f&&originalHits==1,"both sightings identify source once without extra native hit");
    Require(heroEyeQueries&&Get<unsigned>(geometry.data(),0x3C)==0x102u&&Get<unsigned>(observerGeom.data(),0x3C)==0x202u&&Get<unsigned>(victimGeom.data(),0x3C)==0x402u,"vision samples the hero override and leaves physical collision flags intact");
    duplicateHit=true;release();Tick(controller.data());duplicateHit=false;
    Require(attacks==2&&originalHits==3,"duplicate native damage messages cannot repeat eyewitness accusation");
    seeRelease=false;release();seeRelease=true;Tick(controller.data());Require(attacks==2,"arriving only for impact cannot identify thrower");
    release();seeImpact=false;Tick(controller.data());seeImpact=true;Require(attacks==2,"release without seeing impact cannot accuse");
    release();Put(level.data(),0x408C,10.f);Tick(controller.data());Put(level.data(),0x408C,3000.f);Require(attacks==2,"native vision range applies at impact");
    release();Put(level.data(),0x4084,static_cast<unsigned char>(1));Tick(controller.data());Put(level.data(),0x4084,static_cast<unsigned char>(0));Require(attacks==2,"disabled native observer excluded");
    release();Put(level.data(),0x40,0u);Tick(controller.data());Put(level.data(),0x40,1u);Require(attacks==2,"unregistered observer cannot receive crime");
    wall=true;release();wall=false;Tick(controller.data());Require(attacks==2,"wall at release excludes observer");
    release();wall=true;Tick(controller.data());wall=false;Require(attacks==2,"wall at impact excludes observer");
    release();Put(victim.data(),0x928,0.f);Tick(controller.data());Put(victim.data(),0x928,100.f);Require(attacks==2,"corpse hit cannot be interpreted as new attack");
    release();Put(victim.data(),0x5E2,static_cast<unsigned char>(2));Tick(controller.data());Put(victim.data(),0x5E2,static_cast<unsigned char>(1));Require(attacks==2,"nonliving victim state excluded");
    release();hit=false;Tick(controller.data());hit=true;Require(attacks==2,"miss never produces attack");
    release();Put(item.data(),0x58,99u);Tick(controller.data());Put(item.data(),0x58,0u);Require(attacks==2,"catch before hit cancels accusation");
    release();Pointer(engine.data(),0x90,other.data());Tick(controller.data());Pointer(engine.data(),0x90,root.data());Require(attacks==2,"scene transition cancels pending throw");
    release();NativeKnifeThrow::ResetRecovery();Tick(controller.data());Require(attacks==2,"mission lifecycle invalidates witness receipt");
    NativeKnifeThrow::ConfigureWitnesses(false);release();Tick(controller.data());Require(attacks==2,"feature flag restores original perception");
    NativeKnifeThrow::ConfigureWitnesses(true);
    eventId=0x1235;release();Tick(controller.data());eventId=0x1234;Require(attacks==2,"other event cannot fabricate hit");
    eventWeapon=11;release();Tick(controller.data());eventWeapon=10;Require(attacks==2,"other weapon cannot inherit flight witnesses");
    eventSource=78;release();Tick(controller.data());eventSource=99;Require(attacks==2,"foreign projectile source excluded");
    eventVictim=78;release();Tick(controller.data());eventVictim=77;Require(attacks==2,"collision actor must match event receiver");
    NativeKnifeThrow::ConfigureWitnesses(true);release();Tick(controller.data());Require(attacks==3,"fresh release works after all invalidation cases");
    const auto witnessStats=NativeKnifeThrow::Snapshot();
    Require(witnessStats.eyewitnessSignals==3&&witnessStats.eyewitnessLastRef==78&&witnessStats.eyewitnessOccluded>=2,"delivery and occlusion diagnostics");
    // Physical melee/props reuse the interpreted attack branch, including a
    // witness captured before the victim becomes unconscious. No new damage,
    // fabricated observer, hidden-position update or duplicate accusation.
    physicalAssault=true;Put(victim.data(),0x5E2,static_cast<unsigned char>(1));Put(victim.data(),0x928,100.f);
    const unsigned victimRow=0x4080+0x128;Put(level.data(),0x40,2u);Pointer(level.data(),victimRow,victim.data());
    Put(level.data(),victimRow+0xC,600.f);Put(level.data(),victimRow+0x10,.5f);Put(level.data(),victimRow+0x14,0.f);
    NativeKnifeThrow::Assault assault;const auto physicalBefore=attacks,originalBefore=originalHits;
    const auto recognize=[&](unsigned now){return NativeKnifeThrow::TickAssaults(now);};
    seeImpact=false;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!assault.victimSawSource&&!NativeKnifeThrow::DispatchAssault(assault)&&!recognize(assault.tick+300),"stale sight cache does not override the victim's current field of view");
    NativeKnifeThrow::ResetRecovery();seeImpact=true;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&assault.count==1&&assault.victimSawSource,"capture source visibility separately from actual attack witnesses");
    heroX=500;Require(NativeKnifeThrow::DispatchAssault(assault)==1&&attacks==physicalBefore+1&&!victimAttacks,"witness receives attack immediately; victim hit reaction is not replaced synchronously");
    Require(!recognize(assault.tick+199)&&recognize(assault.tick+200)==1&&victimAttacks==1,"identified victim receives hostility after reaction starts, at the last seen source position");heroX=0;
    Require(!NativeKnifeThrow::DispatchAssault(assault)&&originalHits==originalBefore,"crime delivery is once-only and does not replay damage");
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault),"capture before knockout");
    Put(victim.data(),0x5E2,static_cast<unsigned char>(2));
    Require(NativeKnifeThrow::DispatchAssault(assault)==1&&attacks==physicalBefore+2&&victimAttacks==1,"knocking out victim does not erase another NPC's witnessed assault");
    Put(victim.data(),0x5E2,static_cast<unsigned char>(1));wall=true;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault)&&!recognize(assault.tick+300)&&victimAttacks==1,"a hit through occlusion does not reveal its attacker");wall=false;
    NativeKnifeThrow::ResetRecovery();seeRelease=false;
    // Register the victim's real native observer row; it need not be in the
    // source's sight-subject cache at the instant of impact.
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!assault.count&&!assault.victimSawSource&&!NativeKnifeThrow::DispatchAssault(assault),"unseen source is not accused on impact");
    seeImpact=false;Require(!recognize(assault.tick+200),"victim still looking away does not identify source");seeImpact=true;
    heroX=expectedSourceX=50;Require(recognize(assault.tick+300)==1&&victimAttacks==2&&attacks==physicalBefore+2,"turning toward the nearby source identifies its current visible position without inventing a witness");
    Require(!recognize(assault.tick+400),"recognized source is reported only once");heroX=expectedSourceX=0;
    NativeKnifeThrow::ResetRecovery();
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault),"civilian is hit nearby from behind without identifying source");
    // The attacker stays at the hit location. Only the panicking victim moves
    // away, then looks back within its ordinary native vision range.
    victimX=900;victimFleeing=true;Put(level.data(),victimRow+0xC,3000.f);
    fleeingForward=1;Require(!recognize(assault.tick+250),"fleeing civilian is not identified automatically before looking back");fleeingForward=-1;
    Require(recognize(assault.tick+900)==1&&victimAttacks==3,"fleeing civilian can identify the nearby original attacker after turning, without being mistaken for an escaping source");
    victimX=200;victimFleeing=false;Put(level.data(),victimRow+0xC,600.f);
    const auto unidentified=victimAttacks;
    auto unseenHit=[&](){NativeKnifeThrow::ResetRecovery();Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault),"queue unknown nearby hit");};
    unseenHit();victimX=900;victimFleeing=true;Put(level.data(),victimRow+0xC,3000.f);wall=true;
    Require(!recognize(assault.tick+900),"fleeing victim still cannot identify a source hidden behind a wall");wall=false;
    victimX=200;victimFleeing=false;Put(level.data(),victimRow+0xC,600.f);
    unseenHit();wall=true;Require(!recognize(assault.tick+250),"hiding around the corner blocks delayed recognition");wall=false;
    unseenHit();heroX=700;Require(!recognize(assault.tick+250),"source that fled the impact location is not identified");heroX=0;
    unseenHit();Require(!recognize(assault.tick+2501),"a later unrelated sighting cannot identify an old hit");
    unseenHit();Put(victim.data(),0x5E2,static_cast<unsigned char>(2));Require(!recognize(assault.tick+250),"unconscious victim cannot acquire a new sighting");Put(victim.data(),0x5E2,static_cast<unsigned char>(1));
    unseenHit();Pointer(engine.data(),0x90,other.data());Require(!recognize(assault.tick+250),"scene change cancels pending recognition");Pointer(engine.data(),0x90,root.data());
    unseenHit();Pointer(victim.data(),0x6C,other.data());Require(!recognize(assault.tick+250),"model/reference reuse cancels pending recognition");Pointer(victim.data(),0x6C,victimAnimation.data());
    unseenHit();Put(engine.data(),0xBC,static_cast<unsigned char>(1));Require(!recognize(assault.tick+250),"paused gameplay never emits delayed crime");Put(engine.data(),0xBC,static_cast<unsigned char>(0));
    unseenHit();Put(level.data(),victimRow+4,static_cast<unsigned char>(1));Require(!recognize(assault.tick+250),"disabled native observer cannot identify source");Put(level.data(),victimRow+4,static_cast<unsigned char>(0));
    unseenHit();Pointer(other.data(),0,itemTable.data());Pointer(player.data(),0xFD0,other.data());Require(!recognize(assault.tick+250),"a changed disguise is not linked by hidden attacker identity");Pointer(player.data(),0xFD0,nullptr);
    NativeKnifeThrow::ResetRecovery();heroX=2000;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault)&&!recognize(assault.tick+250),"distant unknown shooter/thrower is not identified by a later glance");heroX=0;
    Require(victimAttacks==unidentified&&attacks==physicalBefore+2,"failed recognition never leaks source identity or bystander accusations");
    // Real civilian hit-state drops a late equal-priority identity. Delivery
    // alone must not consume the receipt before the script accepts it.
    NativeKnifeThrow::ResetRecovery();exposeHuman=humanHitFilter=true;identityPackets=0;
    humanData.fill(0);Put(humanData.data(),0x50,2u);Put(humanData.data(),0x64,99u);Put(humanData.data(),0x68,4u);Put(humanData.data(),0x6C,88u);
    Pointer(other.data(),0,itemTable.data());Pointer(player.data(),0xFD0,other.data());expectedDisguise=88;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!assault.victimSawSource&&!NativeKnifeThrow::DispatchAssault(assault),"unknown nearby hit queues late native identity");
    const auto acceptedBefore=NativeKnifeThrow::Snapshot().identityAccepted,retriesBefore=NativeKnifeThrow::Snapshot().identityRetries;
    Require(recognize(assault.tick+200)==1&&identityPackets==1&&victimAttacks==unidentified&&Get<unsigned>(humanData.data(),0x50)==2&&NativeKnifeThrow::Snapshot().identityAccepted==acceptedBefore,"strict hit-state rejects equal priority; a peaceful hero sighting does not acknowledge the attack");
    Require(!recognize(assault.tick+300)&&identityPackets==1,"waiting for hurt state does not spam native perception");
    // The victim HAS seen the source. Preserve that identity/last-seen point
    // after the player goes behind a wall or changes position/clothes.
    wall=true;heroX=700;Pointer(player.data(),0xFD0,nullptr);humanHitFilter=false;
    Require(recognize(assault.tick+600)==1&&identityPackets==2&&Get<unsigned>(humanData.data(),0x64)==99&&Get<unsigned>(humanData.data(),0x6C)==88,"ordinary state accepts retained seen identity after hit filter ends, without revealing a new hidden location");
    Require(NativeKnifeThrow::Snapshot().identityAccepted==acceptedBefore+1&&NativeKnifeThrow::Snapshot().identityRetries==retriesBefore+1&&!recognize(assault.tick+900)&&identityPackets==2,"read-only script acceptance ends retries immediately");
    wall=false;heroX=0;Pointer(player.data(),0xFD0,other.data());
    NativeKnifeThrow::ResetRecovery();humanData.fill(0);Put(humanData.data(),0x68,4u);humanHitFilter=true;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault)&&recognize(assault.tick+200)==1,"retry window starts only after real source visibility");
    const auto rejectedBefore=NativeKnifeThrow::Snapshot().identityUnconfirmed;
    Require(!recognize(assault.tick+2201)&&NativeKnifeThrow::Snapshot().identityUnconfirmed==rejectedBefore+1,"unaccepted script identity expires within a bounded confirmation window");
    NativeKnifeThrow::ResetRecovery();humanData.fill(0);Put(humanData.data(),0x68,4u);
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault)&&recognize(assault.tick+200)==1,"a valid waiting script allows only inspected retries");
    Put(scriptContext.data(),8,78u);const auto lostContextPackets=identityPackets;
    Require(!recognize(assault.tick+600)&&identityPackets==lostContextPackets,"losing the exact script owner before retry cancels without an extra message");Put(scriptContext.data(),8,77u);
    NativeKnifeThrow::ResetRecovery();Put(scriptContext.data(),8,78u);
    const auto unavailableBefore=NativeKnifeThrow::Snapshot().identityUnavailable;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault)&&!NativeKnifeThrow::DispatchAssault(assault)&&recognize(assault.tick+200)==1&&
        NativeKnifeThrow::Snapshot().identityUnavailable==unavailableBefore+1&&!recognize(assault.tick+600),"foreign script context never acknowledges this victim or enables blind retries");Put(scriptContext.data(),8,77u);
    exposeHuman=humanHitFilter=false;expectedDisguise=0;Pointer(player.data(),0xFD0,nullptr);
    NativeKnifeThrow::ResetRecovery();Put(level.data(),0x40,1u);seeRelease=true;
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault),"capture before scene change");
    Pointer(engine.data(),0x90,other.data());Require(!NativeKnifeThrow::DispatchAssault(assault),"scene change cancels physical accusation");Pointer(engine.data(),0x90,root.data());
    Require(NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault),"capture before native model reuse");
    Pointer(victim.data(),0x6C,other.data());Require(!NativeKnifeThrow::DispatchAssault(assault),"reused victim cannot inherit accusation");Pointer(victim.data(),0x6C,victimAnimation.data());
    Put(engine.data(),0xBC,static_cast<unsigned char>(1));Require(!NativeKnifeThrow::CaptureAssault(actor,99,77,object,impact.data(),assault),"paused scene rejects physical perception");Put(engine.data(),0xBC,static_cast<unsigned char>(0));
    NativeKnifeThrow::ResetRecovery();NativeKnifeThrow::ConfigureWitnesses(false);
    Put(item.data(),0x58,0u);Put(geometry.data(),0x3C,0u);Put(sys.data(),0x50,.02f);
    world={10,100,30};itemType=0x28;closeContact=true;
    const float horizontal[]{750,0,0};
    const auto writesBefore=rootWrites,damageBefore=damage;
    Require(NativeKnifeThrow::Begin(object,10,actor,99,horizontal,500)&&rootWrites==writesBefore,
        "a blade launch leaves the native collision pose alone");
    Tick(controller.data());
    Require(damage==damageBefore+1&&basis[0]==-1&&basis[8]==-1&&rootWrites==writesBefore,
        "a first-step impact owns the blade pose even while its native controller is still alive");
    MH_Uninitialize();VirtualFree(image,0,MEM_RELEASE);
    std::puts("PASS native melee: blades/screwdrivers/hammers, native flight/hit, blunt axes, durable embedded extraction, active catch, exact attachment, scene/ref/owner gates and NPC isolation");
}
