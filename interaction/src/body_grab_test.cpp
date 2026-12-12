#define BODY_GRAB_TEST
#include "native_body_disposal.cpp"
#include "body_grab.cpp"
#include <cassert>
#include <cstdio>
#include <vector>

namespace {
template<class T> void Put(void* base,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(base)+off,&value,sizeof(value));}
void Jump(unsigned char* base,unsigned at,void* fn){base[at]=0xB8;Put(base,at+1,reinterpret_cast<std::uintptr_t>(fn));base[at+5]=0xFF;base[at+6]=0xE0;}
struct ActorMemory {
    unsigned char actor[0xB60]{},table[0x704]{},geometry[0x54]{},modifier[0x310]{},ragdoll[0x240]{},solver[8]{},points[16*0x34]{};
    std::uint32_t ref=0;bool exists=true;
    void Init(std::uintptr_t base,std::uint32_t id){
        const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};ref=id;
        Put(actor,0,ptr(table));Put(table,0x6AC,base+0x232330);Put(table,0x6E0,base+0x23A090);Put(table,0x6E4,base+0x234A20);
        Put(table,0x300,base+0x237AC0);Put(table,0x560,base+0x104A30);Put(actor,4,ptr(geometry));
        const float identity[9]{0,0,1,0,1,0,1,0,0};Put(geometry,0,identity);
        Put(actor,0x84,ptr(modifier));Put(actor,0xA3C,static_cast<unsigned char>(0x10));
        Put(modifier,0x308,ptr(ragdoll));Put(ragdoll,0,base+0x381CC0);Put(ragdoll,0x148,ptr(solver));
        Put(ragdoll,0x21B,static_cast<unsigned char>(1));Put(solver,4,ptr(points));
        Put(ragdoll,0x238,ptr(actor));
        for(int i=0;i<16;++i){const float point[3]{500,0,0};Put(points,i*0x34+0xC,point);}
        SetPoint(10,20,0,0);
    }
    void SetPoint(int i,float x,float y,float z){const float point[3]{x,y,z};Put(points,i*0x34+0xC,point);}
    unsigned char& PinActive(int i){return ragdoll[8+20*i];}
    float Target(int i,unsigned axis){float value=0;std::memcpy(&value,ragdoll+12+i*20+axis*4,4);return value;}
};
ActorMemory* actors[512]{};unsigned pinCalls=0,unpinCalls=0,activateCalls=0;bool failPin=false,failWake=false,recycleWake=false,foreignWake=false;
void* disposalOwner=nullptr;void* disposalAction=nullptr;void* disposalPlayer=nullptr;void* disposalManager=nullptr;void* disposalNativeAction=nullptr;
bool rangeAllowed=true;unsigned disposeCalls=0,hideCalls=0,directCalls=0;
unsigned lidCalls=0;

bool clothesAllowed=true;unsigned clothesCalls=0;
bool __fastcall MockCanTakeClothes(void* player,void*,void* owner){assert(player==disposalPlayer&&owner==disposalOwner);return clothesAllowed;}
void __fastcall MockTakeClothes(void* player,void*,void* owner){assert(player==disposalPlayer&&owner==disposalOwner);++clothesCalls;}
unsigned outfitEventCalls=0;
void __fastcall MockOutfitEvent(void* player,void*,void* event){assert(player==disposalPlayer&&event==disposalAction);++outfitEventCalls;}
unsigned doorCalls=0,doorMessage=0;
unsigned doorState=1,doorMappedOverride=0;
unsigned resumeCalls=0;
void* disposalComponent=nullptr;void* alternateAction=nullptr;void* lastRunAction=nullptr;int expectedDisposeKind=7;
unsigned __fastcall MockLidMessage(void* component,void*,unsigned message,void* data){
    assert(component==disposalComponent&&data==nullptr&&(message==0x862||message==0x863));
    ++lidCalls;Put(component,0x38,message==0x863?3u:2u);return 1;
}
std::uintptr_t __cdecl MockResolve(std::uint32_t ref){
    if(ref==0x1234&&disposalPlayer)return reinterpret_cast<std::uintptr_t>(disposalPlayer);
    if(ref==333)return reinterpret_cast<std::uintptr_t>(disposalOwner);
    for(auto* a:actors)if(a&&a->exists&&a->ref==ref)return reinterpret_cast<std::uintptr_t>(a->actor);return 0;
}
void __attribute__((thiscall)) MockUnpinRagdoll(void* ragdoll,int particle){
    ++unpinCalls;for(auto* a:actors)if(a&&a->ragdoll==ragdoll){assert(a->PinActive(particle));a->PinActive(particle)=0;return;}
    unsigned char* bytes=static_cast<unsigned char*>(ragdoll);assert(bytes[8+20*particle]);bytes[8+20*particle]=0;
}
bool railAvailable=false,rebuildSleepingPoints=false;
void __attribute__((thiscall)) MockRail(void* player){Put(player,0x138C,railAvailable?reinterpret_cast<std::uintptr_t>(disposalOwner):std::uintptr_t(0));}
std::uintptr_t __attribute__((thiscall)) MockAction(void* owner,unsigned type){if(owner!=disposalOwner)return 0;
    unsigned actual=0;std::memcpy(&actual,static_cast<unsigned char*>(disposalAction)+0x30,4);
    return actual==type?reinterpret_cast<std::uintptr_t>(disposalAction):0;}
std::uintptr_t __attribute__((thiscall)) MockComponent(void* owner,const char* name){assert(owner==disposalOwner);
    if(!std::strcmp(name,"Action"))return reinterpret_cast<std::uintptr_t>(disposalAction);
    assert(!std::strcmp(name,"BodyContainer"));return reinterpret_cast<std::uintptr_t>(disposalComponent);}
bool __fastcall MockRange(void* action,void*,void* player){
    assert((action==disposalAction||action==alternateAction)&&player==disposalPlayer);unsigned ref=0,flags=0;
    std::memcpy(&ref,static_cast<unsigned char*>(player)+0x3D4,4);std::memcpy(&flags,static_cast<unsigned char*>(player)+0x3D8,4);
    unsigned type=0;std::memcpy(&type,static_cast<unsigned char*>(action)+0x30,4);
    if(type==23||type==30)assert(ref==111&&(flags&0x800));return rangeAllowed;
}
void __attribute__((thiscall)) MockStart(void* player,int kind,std::uint32_t ref,void* container){
    assert(player==disposalPlayer&&kind==expectedDisposeKind&&ref==111&&
        container==(kind==4?nullptr:disposalOwner)&&!BodyGrab::OwnedMask());
    assert(!actors[0]->PinActive(10));++disposeCalls;
    assert(!actors[0]->PinActive(11));
    Put(disposalNativeAction,4,0x10000009u);Put(disposalNativeAction,0x10,reinterpret_cast<std::uintptr_t>(actors[0]->actor));
    Put(disposalNativeAction,0x14,reinterpret_cast<std::uintptr_t>(container));Put(disposalManager,4,reinterpret_cast<std::uintptr_t>(disposalNativeAction));
}
void __attribute__((thiscall)) MockHide(void* action){assert(action==disposalAction);++hideCalls;Put(action,0x48,1u);}
bool __attribute__((thiscall)) MockCanAction(void*,void*,bool,bool,bool){return true;}
void __attribute__((thiscall)) MockRun(void* action,std::uint32_t ref){assert((action==disposalAction||action==alternateAction)&&ref==0x1234);lastRunAction=action;
    unsigned type=0;std::memcpy(&type,static_cast<unsigned char*>(action)+0x30,4);
    assert(type!=2&&type!=3&&(type!=29||doorMappedOverride==6));++directCalls;}
unsigned __attribute__((thiscall)) MockMap(void* control,unsigned type,void* action,bool extra){
    assert(control==static_cast<unsigned char*>(disposalPlayer)+0x81C&&!extra);
    assert(action==disposalAction||action==alternateAction);return type==29?(doorMappedOverride?doorMappedOverride:doorState==1?2u:3u):type==2?2u:type==3?3u:type==5?18u:40u;
}
unsigned dispatchCalls=0;
bool __attribute__((thiscall)) MockDispatch(void* control){
    ++dispatchCalls;
    assert(control==static_cast<unsigned char*>(disposalPlayer)+0x81C);
    std::uintptr_t action=0;std::memcpy(&action,static_cast<unsigned char*>(disposalPlayer)+0x830,4);
    MockRun(reinterpret_cast<void*>(action),0x1234);return true;
}
void __cdecl MockDoor(void* owner,std::uint32_t ref){assert(owner==disposalOwner&&ref==0x1234);++doorCalls;}
unsigned __attribute__((thiscall)) MockCommand(void* owner,unsigned message,void* data,void* sender){
    assert(owner==disposalOwner&&message==0x321&&data&&!sender);Put(data,0,doorState);return 0;}
void* fixturePlayer=nullptr;
std::uint32_t __attribute__((thiscall)) MockRef(void* actor){
    if(actor==fixturePlayer)return 0x1234;
    for(auto* a:actors)if(a&&a->exists&&a->actor==actor)return a->ref;
    return actor==disposalOwner?333u:0u;
}
bool __attribute__((thiscall)) MockPin(void* modifier,int particle,const float* target){
    ++pinCalls;assert(particle>=0&&particle<16);
    std::uintptr_t rag=0,solver=0,points=0;
    std::memcpy(&rag,static_cast<unsigned char*>(modifier)+0x308,4);assert(rag);
    std::memcpy(&solver,reinterpret_cast<void*>(rag+0x148),4);assert(solver);
    std::memcpy(&points,reinterpret_cast<void*>(solver+4),4);assert(points);
    auto* bytes=reinterpret_cast<unsigned char*>(rag);auto& pinned=bytes[8+20*particle];
        if(failPin){pinned=0;return false;}
        // Verified 570A60 releases an active pin after 20 strained updates.
        float point[3]{};std::memcpy(point,reinterpret_cast<void*>(points+particle*0x34+0xC),12);
        unsigned strain=0;std::memcpy(&strain,bytes+4+particle*20,4);
        strain=pinned&&BodyGrab::DistanceSquared(point,target)>2500?strain+1:0;
        Put(bytes,4+particle*20,strain);
        if(strain>=20){pinned=0;return false;}
        pinned=1;std::memcpy(bytes+12+particle*20,target,12);return true;
}
void __attribute__((thiscall)) MockUnpin(void* modifier,int particle){
    ++unpinCalls;for(auto* a:actors)if(a&&a->modifier==modifier){assert(a->PinActive(particle));a->PinActive(particle)=0;return;}
    assert(false);
}
bool __attribute__((thiscall)) MockActivate(void* actor,bool active,bool forced,bool player){
    ++activateCalls;assert(active&&forced);
    if(!player)++resumeCalls;
    for(auto* a:actors)if(a&&a->actor==actor){
        if(failWake)return false;
        if(rebuildSleepingPoints)a->SetPoint(10,20,0,0);
        if(recycleWake){a->exists=false;return true;}
        std::uintptr_t modifier=0,rag=0;std::memcpy(&modifier,a->actor+0x84,4);
        std::memcpy(&rag,reinterpret_cast<void*>(modifier+0x308),4);if(!rag)rag=reinterpret_cast<std::uintptr_t>(a->ragdoll);
        if(foreignWake){const float foreign[3]{999,0,0};Put(reinterpret_cast<void*>(rag),12+10*20,foreign);}
        Put(reinterpret_cast<void*>(modifier),0x308,rag);Put(reinterpret_cast<void*>(rag),0x21B,static_cast<unsigned char>(1));return true;
    }
    assert(false);return false;
}
struct Fixture {
    unsigned char* exe=nullptr;unsigned char data[0xA48]{},player[0x1600]{};
    unsigned char nearActions[0x1C]{},block[0x30]{},container[0x100]{},action[0x100]{},manager[8]{},nativeAction[0x40]{};
    unsigned char component[0xC0]{};
    ActorMemory a,b;BodyGrab::Frame frame{};
    Fixture(){
        using namespace BodyGrab;
        exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5B0000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(exe);
        const auto base=reinterpret_cast<std::uintptr_t>(exe);executable=0;
        BodyDisposal::executable=0;BodyDisposal::enabled=false;
        assert(!Initialize(base));
        Put(exe,0xE5BE0,kResolve);Put(exe,0xE5BC0,kReference);Put(exe,0x6EF60,kPin);Put(exe,0x6EF80,kUnpin);Put(exe,0x237AC0,kActivate);
        Put(exe,0x16FFB0,kUnpinRagdoll);
        const auto prefix=[&](unsigned rva,const char* hex){for(unsigned i=0;hex[2*i];++i){const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};exe[rva+i]=static_cast<unsigned char>((digit(hex[2*i])<<4)|digit(hex[2*i+1]));}};
        prefix(0x1FA4A0,"81ec18010000538b9c2420010000");prefix(0x201C90,"538b5c240c85db568bf1");
        prefix(0x12B070,"83494801c3");prefix(0x12B5E0,"578bf9f64748057406");prefix(0x10EF60,"8b0168e0277700ff9000010000");
        prefix(0x1F1F40,"81eca400000053568bf1");
        prefix(0x12B890,"5356578b7c2410578bf1");
        prefix(0x2172F0,"8b44240483ec0883f82a57");prefix(0x216280,"53568bf18b460c8d48fe");
        prefix(0x1C1820,"8b4424088b4c24048b1189442408");prefix(0x1C1850,"8b4424088b4c24048b1189442408");
        prefix(0xE7770,"538b5c240856578b7c24148bf18b06");
        prefix(0x1C78F0,"a180ef9a0085c07501cc");
        prefix(0x1F6610,"83ec0c56578bf98b87d00f0000");prefix(0x201AA0,"568bf18b06ff9094030000");
        prefix(0x2A4110,"8b44240850e8c61ae4ff83c40485c0750332c0c38b0d3c088200568bb1440a00008b881c090000e8841ae4ff3bc60f94c05ec3");
        assert(Initialize(base));
        // Execute the real verified predicate bytes in this fixture. Relocate
        // only its two native REF calls and its absolute game-data pointer.
        Put(exe,0x2A4116,static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&MockResolve)-(base+0x2A411A)));
        Put(exe,0x2A4126,base+0x42083C);
        Put(exe,0x2A4138,static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&MockRef)-(base+0x2A413C)));
        BodyDisposal::originalDragged=reinterpret_cast<BodyDisposal::DraggedFn>(base+0x2A4110);
        resolve=MockResolve;reference=MockRef;pin=MockPin;unpin=MockUnpin;activate=MockActivate;
        unpinRagdoll=MockUnpinRagdoll;BodyDisposal::updateRail=MockRail;
        BodyDisposal::resolve=MockResolve;BodyDisposal::actionFor=MockAction;BodyDisposal::start=MockStart;BodyDisposal::hide=MockHide;
        BodyDisposal::componentFor=MockComponent;
        for(unsigned rva:{0x1F6610u,0x201AA0u}){exe[rva]=0xb8;
            Put(exe,rva+1,rva==0x1F6610?reinterpret_cast<std::uintptr_t>(&MockCanTakeClothes):reinterpret_cast<std::uintptr_t>(&MockTakeClothes));
            exe[rva+5]=0xff;exe[rva+6]=0xe0;}
        exe[0x12B5E0]=0xb8;Put(exe,0x12B5E1,reinterpret_cast<std::uintptr_t>(&MockRange));exe[0x12B5E5]=0xff;exe[0x12B5E6]=0xe0;
        exe[0x12B890]=0xb8;Put(exe,0x12B891,reinterpret_cast<std::uintptr_t>(&MockRun));exe[0x12B895]=0xff;exe[0x12B896]=0xe0;
        for(unsigned rva:{0x1C1820u,0x1C1850u,0xE7770u}){exe[rva]=0xb8;
            Put(exe,rva+1,rva==0xE7770?reinterpret_cast<std::uintptr_t>(&MockCommand):reinterpret_cast<std::uintptr_t>(&MockDoor));
            exe[rva+5]=0xff;exe[rva+6]=0xe0;}
        exe[0x1C78F0]=0xb8;Put(exe,0x1C78F1,reinterpret_cast<std::uintptr_t>(&MockLidMessage));exe[0x1C78F5]=0xff;exe[0x1C78F6]=0xe0;
        held[0]=held[1]={};armed[0]=armed[1]=wasDown[0]=wasDown[1]=false;
        lastPlayer=0;lastGeneration=lastCalibration=lastTick=0;mask=grabs=releases=rejected=updates=0;refs[0]=refs[1]=0;
        wakeAttempts=wakeFailures=noCandidate=0;
        lastReleaseReason=poseHolds=leadLimited=0;
        for(auto& counter:releaseReasons)counter=0;
        for(auto& counter:pinFailures)counter=0;solverRefreshes=disposals=disposalRejected=0;disposalAvailable=false;disposalQueryTick=0;
        physicsRecoveries=leaseCleanups=0;
        disposalOwner=disposalAction=disposalPlayer=disposalManager=disposalNativeAction=nullptr;
        rangeAllowed=true;disposeCalls=hideCalls=directCalls=0;
        doorCalls=doorMessage=0;
        doorState=1;Put(exe,0x5AE07C,0x321u);
        resumeCalls=0;
        disposalComponent=nullptr;expectedDisposeKind=7;
        railAvailable=false;
        pinCalls=unpinCalls=activateCalls=0;failPin=failWake=recycleWake=foreignWake=false;
        for(auto& actor:actors)actor=nullptr;
        actors[0]=&a;actors[1]=&b;a.Init(base,111);b.Init(base,222);b.SetPoint(10,200,0,0);
        Put(exe,0x42083C,reinterpret_cast<std::uintptr_t>(data));Put(exe,0x4BA0C0,base);
        frame.player=reinterpret_cast<std::uintptr_t>(player);frame.generation=1;frame.calibration=1;frame.tick=100;
        frame.enabled=frame.gameplay=frame.focused=true;frame.hands[0].valid=frame.hands[0].available=true;
        fixturePlayer=player;Put(data,0xA44,0x1234u);Put(data,0xA40,frame.player);Put(data,8,std::uint32_t(2));Put(data,0xC,reinterpret_cast<std::uintptr_t>(a.actor));
        Put(data,0x10,reinterpret_cast<std::uintptr_t>(b.actor));
    }
    ~Fixture(){frame.enabled=false;Step();VirtualFree(exe,0,MEM_RELEASE);BodyGrab::executable=0;}
    void Step(){frame.tick+=10;BodyGrab::Tick(frame);}
    void Grab(){frame.hands[0].down=false;Step();frame.hands[0].down=true;Step();assert(BodyGrab::OwnedMask()==1);}
    void Disposal(){
        const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};const auto base=ptr(exe);
        Put(player,0x81C,base+0x390E5C);Jump(exe,0x2172F0,reinterpret_cast<void*>(&MockMap));Jump(exe,0x216280,reinterpret_cast<void*>(&MockDispatch));
        disposalOwner=container;disposalAction=action;disposalPlayer=player;disposalManager=manager;disposalNativeAction=nativeAction;
        Put(player,0,base+0x390E8C);Put(exe,0x390E8C+0x3CC,base+0x1FA4A0);Put(player,0x17C,ptr(manager));
        Put(player,0x3C8,ptr(nearActions));Put(nearActions,4,ptr(block));Put(nearActions,8,ptr(block));Put(nearActions,0xC,1);Put(nearActions,0x10,1);Put(nearActions,0x14,1);Put(nearActions,0x18,1);
        Put(block,8,1);Put(block,0x10,333u);
        Put(container,0,base+0x380000);Put(exe,0x380000+0x100,base+0xE6FC0);
        Put(action,0,base+0x377C54);Put(exe,0x377C54+0x90,base+0x12B5E0);Put(exe,0x377C54+0x98,base+0x12B890);
        Put(action,0x30,23u);Put(action,0x24,ptr(container));
    }
};
void HoldAndRelease(){
    Fixture f;f.frame.hands[0].down=true;f.Step();assert(!BodyGrab::OwnedMask()&&!pinCalls); // neutral re-arm
    f.Grab();assert(f.a.Target(10,0)==20); // Preserve initial hand-to-limb offset.
    f.frame.hands[0].position[0]=10;f.Step();assert(f.a.Target(10,0)==23); // 3m/s maximum, no teleport.
    const auto stats=BodyGrab::Snapshot();assert(stats.grabs==1&&stats.updates==1&&stats.actorRefs[0]==111&&stats.actorObjects[0]==reinterpret_cast<std::uintptr_t>(f.a.actor));
    f.frame.hands[0].down=false;f.Step();assert(!BodyGrab::OwnedMask()&&unpinCalls==1&&!f.a.PinActive(10));
}
void GatesAndRearm(){
    for(unsigned gate=0;gate<7;++gate){
        Fixture f;f.Grab();
        switch(gate){case 0:f.frame.focused=false;break;case 1:f.frame.gameplay=false;break;case 2:f.frame.enabled=false;break;
        case 3:f.frame.hands[0].valid=false;break;case 4:f.frame.hands[0].available=false;break;
        case 5:++f.frame.calibration;break;default:++f.frame.generation;}
        f.Step();if(gate==3)for(int n=0;n<10;++n)f.Step();
        assert(!BodyGrab::OwnedMask()&&unpinCalls==1);
        f.frame.focused=f.frame.gameplay=f.frame.enabled=f.frame.hands[0].valid=f.frame.hands[0].available=true;
        f.Step();assert(!BodyGrab::OwnedMask());f.Grab();assert(BodyGrab::OwnedMask()==1);
    }
}
void CandidateGuards(){
    for(unsigned denied=0;denied<8;++denied){
        Fixture f;
        switch(denied){case 0:f.a.actor[0xA3C]=0;break;case 1:f.a.actor[0x5E2]=1;break;
        case 2:Put(f.a.actor,0x91C,std::uintptr_t(7));break;case 3:f.a.PinActive(10)=1;break;
        case 4:f.a.actor[0x5E2]=3;break;case 5:f.a.actor[0xA3D]=0x20;break;
        case 6:Put(f.a.table,0x300,std::uintptr_t(9));break;
        default:Put(f.a.table,0x6AC,std::uintptr_t(9));}
        f.Step();f.frame.hands[0].down=true;f.Step();assert(!BodyGrab::OwnedMask()&&!pinCalls);
    }
    Fixture f;f.a.SetPoint(10,80,0,0);f.Step();f.frame.hands[0].down=true;f.Step();assert(!BodyGrab::OwnedMask());
}
void StandingReach(){
    for(unsigned h=0;h<2;++h){
        Fixture f;
        f.frame.hands[1-h].available=false;
        auto& hand=f.frame.hands[h];hand.valid=hand.available=true;
        hand.position[1]=115;
        f.Step();hand.down=true;f.Step();
        assert(!BodyGrab::OwnedMask()); // An undirected distant grip cannot select a body.
        hand.down=false;hand.aim[1]=-1;f.Step();
        BodyGrab::Hint preview{};
        assert(BodyGrab::Preview(f.frame,preview)&&preview.ref==111);
        hand.down=true;f.Step();
        assert(BodyGrab::OwnedMask()==(1u<<h)&&f.a.PinActive(10)&&f.a.Target(10,1)==0);
    }
}
void SleepingBodies(){
    {Fixture f;f.a.ragdoll[0x21B]=0;f.a.SetPoint(10,500,0,0);
        rebuildSleepingPoints=true;f.Grab();rebuildSleepingPoints=false;
        assert(activateCalls==1&&pinCalls==1&&f.a.PinActive(10));}

    {Fixture f;f.a.ragdoll[0x21B]=0;f.a.actor[0x5E2]=2;f.Grab();
        assert(activateCalls==1&&BodyGrab::Snapshot().wakeAttempts==1);}
    {Fixture f;Put(f.a.modifier,0x308,std::uintptr_t(0));const float feet[3]{0,0,170};Put(f.a.geometry,0x24,feet);
        f.Grab();assert(activateCalls==1&&pinCalls==1&&f.a.PinActive(10));} // Root may be far from the wrist.
    {Fixture f;Put(f.a.modifier,0x308,std::uintptr_t(0));f.a.SetPoint(10,100,0,0);
        f.Step();f.frame.hands[0].down=true;f.Step();assert(activateCalls==1&&!pinCalls&&!BodyGrab::OwnedMask());
        assert(BodyGrab::Snapshot().noCandidate==1);} // Wake never relaxes the physical limb radius.
    {Fixture f;Put(f.a.modifier,0x308,std::uintptr_t(0));const float distant[3]{201,0,0};Put(f.a.geometry,0x24,distant);
        f.Step();f.frame.hands[0].down=true;f.Step();assert(!activateCalls&&!pinCalls);}
    for(bool recycled:{false,true}){Fixture f;f.a.ragdoll[0x21B]=0;failWake=!recycled;recycleWake=recycled;
        f.Step();f.frame.hands[0].down=true;f.Step();assert(activateCalls==1&&!pinCalls&&!BodyGrab::OwnedMask());
        assert(BodyGrab::Snapshot().wakeFailures==1);}
    {Fixture f;Put(f.a.modifier,0x308,std::uintptr_t(0));Put(f.b.modifier,0x308,std::uintptr_t(0));
        const float second[3]{100,0,0};Put(f.b.geometry,0x24,second);f.Grab();assert(activateCalls==1);}
}
void NativeOwnershipAndLifecycle(){
    {Fixture f;f.Grab();f.a.exists=false;f.Step();assert(!BodyGrab::OwnedMask()&&!unpinCalls);}
    {Fixture f;f.Grab();Put(f.a.modifier,0x308,reinterpret_cast<std::uintptr_t>(f.b.ragdoll));f.Step();assert(!BodyGrab::OwnedMask()&&unpinCalls==1&&!f.a.PinActive(10));}
    {Fixture f;f.Grab();const float foreign[3]{30,0,0};Put(f.a.ragdoll,12+10*20,foreign);f.Step();assert(!BodyGrab::OwnedMask()&&!unpinCalls);}
    {Fixture f;f.Grab();Put(f.a.actor,0x91C,std::uintptr_t(7));f.Step();assert(!BodyGrab::OwnedMask()&&!unpinCalls);}
    {Fixture f;f.Grab();Put(f.a.ragdoll,0x238,reinterpret_cast<std::uintptr_t>(f.b.actor));f.Step();assert(!BodyGrab::OwnedMask()&&!unpinCalls);}
    {Fixture f;f.Grab();f.frame.hands[0].position[0]=200;f.Step();assert(BodyGrab::OwnedMask()==1&&!unpinCalls);}
    {Fixture f;f.Grab();failPin=true;f.Step();assert(!BodyGrab::OwnedMask()&&!unpinCalls);}
}
void BothHands(){
    Fixture f;f.frame.hands[1].valid=f.frame.hands[1].available=true;f.a.SetPoint(11,-20,0,0);
    f.Step();f.frame.hands[0].down=f.frame.hands[1].down=true;f.Step();
    assert(BodyGrab::OwnedMask()==3&&f.a.PinActive(10)&&f.a.PinActive(11));
    const auto calls=activateCalls;f.Step();assert(activateCalls==calls+1&&BodyGrab::OwnedMask()==3);
    f.frame.hands[0].down=false;f.Step();assert(BodyGrab::OwnedMask()==2&&!f.a.PinActive(10)&&f.a.PinActive(11));
    assert(!resumeCalls);f.frame.hands[1].down=false;f.Step();assert(resumeCalls==1&&!BodyGrab::OwnedMask());
}
void HandAttachment(){
    Fixture f;f.Grab();assert(f.a.Target(10,0)==20); // No acquisition teleport.
    f.Step();assert(std::abs(f.a.Target(10,0)-19.f)<.0001f);
    for(unsigned i=0;i<24;++i)f.Step();
    assert(std::abs(f.a.Target(10,0))<.0001f&&BodyGrab::OwnedMask()==1);
    // Once attached, a slow hand motion moves the same point without a
    // permanent search-radius offset. The native pin remains speed limited.
    f.frame.hands[0].position[0]=2;f.Step();assert(f.a.Target(10,0)==2);
    f.frame.hands[0].position[0]=20;f.Step();assert(std::abs(f.a.Target(10,0)-5.f)<.0001f);
    // Repeating the same timestamp must not advance either attachment motion.
    const auto target=f.a.Target(10,0);BodyGrab::Tick(f.frame);assert(f.a.Target(10,0)==target);
}
void VisibleGripUsesActualEndpoint(){
    Fixture f;f.Grab();f.a.SetPoint(10,17,3,2);f.Step();
    const auto calls=pinCalls,activations=activateCalls;const auto target=f.a.Target(10,0);
    unsigned char saved[sizeof(f.a)];std::memcpy(saved,&f.a,sizeof(f.a));
    float point[3]{-1,-2,-3};
    assert(BodyGrab::GripPoint(f.frame.player,0,f.frame.tick,point));
    assert(point[0]==17&&point[1]==3&&point[2]==2&&point[0]!=target);
    assert(pinCalls==calls&&activateCalls==activations&&!std::memcmp(saved,&f.a,sizeof(f.a)));
    const auto rejected=[&](std::uintptr_t player,unsigned hand,std::uint32_t tick){
        const float keep[3]{91,92,93};std::memcpy(point,keep,sizeof(keep));
        assert(!BodyGrab::GripPoint(player,hand,tick,point)&&!std::memcmp(point,keep,sizeof(keep)));
    };
    rejected(f.frame.player,1,f.frame.tick);rejected(f.frame.player+1,0,f.frame.tick);
    rejected(f.frame.player,0,f.frame.tick+101);rejected(f.frame.player,2,f.frame.tick);
    assert(!BodyGrab::GripPoint(f.frame.player,0,f.frame.tick,nullptr));
    Put(f.data,0xA40,f.frame.player+4);rejected(f.frame.player,0,f.frame.tick);
    Put(f.data,0xA40,f.frame.player);
    // Solver storage may change while this exact pin lease stays valid.
    unsigned char replacement[16*0x34]{};std::memcpy(replacement,f.a.points,sizeof(replacement));
    const float moved[3]{24,6,4};Put(replacement,10*0x34+0xC,moved);Put(f.a.solver,4,reinterpret_cast<std::uintptr_t>(replacement));
    assert(BodyGrab::GripPoint(f.frame.player,0,f.frame.tick,point)&&!std::memcmp(point,moved,sizeof(moved)));
    // Native ownership/takeover invalidates the visual grip immediately,
    // rather than pulling the player's wrist to an unrelated actor or pin.
    const float foreign[3]{30,0,0};Put(f.a.ragdoll,12+10*20,foreign);rejected(f.frame.player,0,f.frame.tick);
    Put(f.a.ragdoll,12+10*20,target); // only X was different
    f.frame.hands[0].down=false;f.Step();rejected(f.frame.player,0,f.frame.tick);
}
void RenderGripUsesExactSolverStep(){
    Fixture f;f.Grab();
    float point[3]{};
    const auto render=[&](unsigned pair,unsigned eye,bool sameSimulation){
        return BodyGrab::RenderGripPoint(f.frame.player,0,f.frame.tick,{pair,eye,true,sameSimulation},point);
    };
    f.a.SetPoint(10,17,0,0);
    assert(render(1,0,true)&&point[0]==17);
    f.a.SetPoint(10,20,0,0);
    assert(render(2,0,true)&&point[0]==20);
    f.a.SetPoint(10,22,0,0);
    assert(render(2,1,true)&&point[0]==20);
    assert(render(3,0,true)&&point[0]==22);

    f.a.SetPoint(10,35,0,0);
    assert(render(4,0,false)&&point[0]==35);
    f.a.SetPoint(10,65,0,0);
    assert(render(4,1,false)&&point[0]==65); // Sequential draw sees the new live solver step.
    f.frame.hands[0].down=false;f.Step();
    f.a.SetPoint(10,68,0,0);
    assert(!render(5,0,true)&&point[0]==65);
}
void StrainAndPoseGap(){
    Fixture f;f.Grab();f.frame.hands[0].position[0]=90;
    for(int n=0;n<80;++n){f.Step();assert(BodyGrab::OwnedMask()==1&&f.a.Target(10,0)<=60.001f);}
    assert(!BodyGrab::Snapshot().rejected&&unpinCalls==0); // Native break counter cannot reach20.
    f.frame.hands[0].valid=false;
    const auto target=f.a.Target(10,0);const auto calls=pinCalls;
    for(int n=0;n<5;++n)f.Step();
    assert(BodyGrab::OwnedMask()==1&&pinCalls==calls&&f.a.Target(10,0)==target);
    f.frame.hands[0].valid=true;f.Step();assert(BodyGrab::OwnedMask()==1);
    f.frame.hands[0].valid=false;f.frame.hands[0].down=false;f.Step();
    assert(!BodyGrab::OwnedMask()&&unpinCalls==1); // Real button-up beats pose grace.
}
void WalkingAndPhysicsRefresh(){
    Fixture f;f.Grab();const auto acquired=activateCalls;
    // The body initially lags/sticks to a collision while the player walks.
    // Old code released at 1.25m before its safe tension clamp could run.
    for(int n=0;n<300;++n){
        f.frame.hands[0].position[0]+=2;
        f.Step();assert(BodyGrab::OwnedMask()==1&&!unpinCalls);
        assert(f.a.Target(10,0)<=60.001f);
    }
    assert(activateCalls==acquired+300&&BodyGrab::Snapshot().leadLimited>0);
    // Once collision clears the same limb follows across world coordinates;
    // distance traveled since acquisition does not define a new pickup.
    for(int n=0;n<300;++n){
        f.a.SetPoint(10,f.a.Target(10,0),0,0);f.Step();
        assert(BodyGrab::OwnedMask()==1);
    }
    assert(f.a.Target(10,0)>590);
    f.frame.hands[0].down=false;f.Step();
    assert(!BodyGrab::OwnedMask()&&unpinCalls==1&&BodyGrab::Snapshot().releaseReasons[4]==1);
    f.Grab();failWake=true;f.Step();
    assert(!BodyGrab::OwnedMask()&&BodyGrab::Snapshot().releaseReasons[14]==1);
    for(bool recycled:{false,true}){
        Fixture changed;changed.Grab();const auto calls=pinCalls;
        recycleWake=recycled;foreignWake=!recycled;changed.Step();
        assert(!BodyGrab::OwnedMask()&&!unpinCalls&&pinCalls==calls);
        assert(BodyGrab::Snapshot().releaseReasons[5]==1);
    }
}
void TimeDiscontinuity(){
    for(bool reversed:{false,true}){
        Fixture f;f.Grab();f.frame.tick=reversed?f.frame.tick-1:f.frame.tick+101;
        BodyGrab::Tick(f.frame);assert(!BodyGrab::OwnedMask()&&unpinCalls==1);
        f.Step();assert(!BodyGrab::OwnedMask());f.Grab();assert(BodyGrab::OwnedMask()==1);
    }
    Fixture f;f.frame.tick=0xFFFFFFD0u;f.Grab();f.frame.tick=5;
    BodyGrab::Tick(f.frame);assert(BodyGrab::OwnedMask()==1&&!unpinCalls);
}
void SolverRebuildAndRelease(){
    Fixture f;f.Grab();unsigned char replacement[16*0x34]{};
    std::memcpy(replacement,f.a.points,sizeof(replacement));Put(f.a.solver,4,reinterpret_cast<std::uintptr_t>(replacement));
    f.Step();assert(BodyGrab::OwnedMask()==1&&BodyGrab::Snapshot().solverRefreshes==1);
    f.frame.hands[0].down=false;f.Step();assert(!f.a.PinActive(10)&&unpinCalls==1);
    assert(resumeCalls==1);
    f.Grab();Put(f.a.solver,4,reinterpret_cast<std::uintptr_t>(f.a.points));
    f.frame.enabled=false;f.Step();assert(!f.a.PinActive(10)&&unpinCalls==2); // Cleanup before another valid hand update.
}
void DisposeHeldBody(){
    Fixture f;f.Disposal();f.Grab();Put(f.player,0x3D4,765u);Put(f.player,0x3D8,0x41u);
    f.frame.hidePressed=true;rangeAllowed=false;f.Step();
    assert(!disposeCalls&&!hideCalls&&BodyGrab::OwnedMask()==1&&f.a.PinActive(10));
    unsigned ref=0,flags=0;std::memcpy(&ref,f.player+0x3D4,4);std::memcpy(&flags,f.player+0x3D8,4);assert(ref==765&&flags==0x41);
    rangeAllowed=true;f.Step();assert(disposeCalls==1&&hideCalls==1&&!BodyGrab::OwnedMask());
    assert(BodyGrab::Snapshot().disposals==1&&BodyGrab::Snapshot().releaseReasons[15]==1);
    std::memcpy(&ref,f.player+0x3D4,4);std::memcpy(&flags,f.player+0x3D8,4);assert(ref==765&&flags==0x41);
    for(unsigned gate=0;gate<4;++gate){Fixture denied;denied.Disposal();denied.Grab();
        switch(gate){case 0:Put(denied.action,0x48,1u);break;case 1:Put(denied.action,0x30,9u);break;
        case 2:Put(denied.block,4,reinterpret_cast<std::uintptr_t>(denied.block));break;
        default:Put(denied.player,0x3D8,0x800u);}
        denied.frame.hidePressed=true;denied.Step();assert(!disposeCalls&&BodyGrab::OwnedMask()==1&&denied.a.PinActive(10));
    }
}
void NativeDragGate(){
    Fixture f;f.Disposal();BodyDisposal::originalCanAction=MockCanAction;
    BodyDisposal::Configure(true,reinterpret_cast<std::uintptr_t>(f.player));Put(f.action,0x30,9u);
    assert(!BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));
    Put(f.action,0x30,23u);assert(BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));
    const auto now=GetTickCount();BodyDisposal::ObserveUse(true,false,now);
    for(unsigned type:{13u,14u,19u}){
        Put(f.action,0x30,type);assert(!BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));
    }
    BodyDisposal::ObserveUse(true,true,now);assert(!BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));
    const bool preview=BodyDisposal::SetMenuPreview(true);assert(BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));BodyDisposal::SetMenuPreview(preview);
    BodyDisposal::explicitUse=true;assert(BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));BodyDisposal::explicitUse=false;
    BodyDisposal::ObserveUse(true,true,now);
    assert(!BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false)); // Held X / looking back does not renew entry.
    BodyDisposal::ObserveUse(false,false,now);
    assert(BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false)); // Turning VR off restores native traversal.
    Put(f.action,0x30,9u);BodyDisposal::Configure(false,reinterpret_cast<std::uintptr_t>(f.player));
    assert(BodyDisposal::CanAction(f.player,nullptr,f.action,false,false,false));
}
void BodyContainerKinds(){
    for(unsigned subtype=0;subtype<3;++subtype){Fixture f;f.Disposal();
        disposalComponent=f.component;expectedDisposeKind=subtype==0?3:subtype==1?2:6;
        Put(f.action,0x30,30u);Put(f.component,0,reinterpret_cast<std::uintptr_t>(f.exe)+0x38A714);
        Put(f.component,0x24,reinterpret_cast<std::uintptr_t>(f.container));Put(f.component,0x3C,subtype);
        f.Grab();f.frame.hidePressed=true;f.Step();assert(disposeCalls==1&&!hideCalls&&!BodyGrab::OwnedMask());
    }
    for(unsigned reason=0;reason<5;++reason){Fixture f;f.Disposal();disposalComponent=f.component;
        Put(f.action,0x30,30u);Put(f.component,0,reinterpret_cast<std::uintptr_t>(f.exe)+0x38A714);
        Put(f.component,0x24,reinterpret_cast<std::uintptr_t>(f.container));
        switch(reason){case 0:Put(f.component,0x44,111u);break;case 1:Put(f.component,0x38,1u);break;
        case 2:Put(f.component,0x38,3u);break;case 3:Put(f.component,0x3C,99u);break;default:Put(f.component,0,std::uintptr_t(1));}
        f.Grab();f.frame.hidePressed=true;f.Step();assert(!disposeCalls&&BodyGrab::OwnedMask()==1);
    }
}
void ExtendedReachAndTwoHandDisposal(){
    Fixture f;f.Disposal();f.a.SetPoint(10,55,0,0);f.Grab();
    assert(BodyGrab::OwnedMask()==1);f.frame.hands[1].available=f.frame.hands[1].valid=true;
    f.a.SetPoint(11,-20,0,0);f.Step();f.frame.hands[1].down=true;f.Step();assert(BodyGrab::OwnedMask()==3);
    f.frame.hidePressed=true;f.Step();assert(disposeCalls==1&&!BodyGrab::OwnedMask()&&resumeCalls==1);
    assert(BodyGrab::Snapshot().releaseReasons[15]==2);
}
void SleepRecoveryAndExtremities(){
    // Camera/LOD may detach the physics object while grip remains held.
    Fixture f;f.Grab();Put(f.a.modifier,0x308,std::uintptr_t(0));f.Step();
    assert(BodyGrab::OwnedMask()==1&&f.a.PinActive(10)&&BodyGrab::Snapshot().physicsRecoveries==1);
    f.frame.hands[0].position[2]=80;f.Step();assert(BodyGrab::OwnedMask()==1);
    Put(f.a.modifier,0x308,std::uintptr_t(0));f.frame.hands[0].down=false;f.Step();
    assert(!BodyGrab::OwnedMask()&&!f.a.PinActive(10)); // Old lease is cleared even without a modifier link.
    for(int particle=0;particle<16;++particle){Fixture body;body.a.SetPoint(10,500,0,0);body.a.SetPoint(particle,30,0,0);
        body.Step();body.frame.hands[0].down=true;body.Step();
        const bool extremity=particle==10||particle==11||particle==14||particle==15;
        assert((BodyGrab::OwnedMask()!=0)==extremity&&body.a.PinActive(particle)==extremity);
        body.frame.hands[0].down=false;body.Step();assert(!body.a.PinActive(particle));}
}
void RailDisposal(){
    Fixture f;f.Disposal();Put(f.action,0x48,1u);f.Grab();f.frame.hidePressed=true;
    f.Step();assert(BodyGrab::OwnedMask()==1&&!disposeCalls);
    railAvailable=true;expectedDisposeKind=4;f.Step();assert(!BodyGrab::OwnedMask()&&disposeCalls==1&&!hideCalls);
}
void ReplacementPhysics(){
    unsigned char replacement[0x240]{},modifier[0x310]{};Fixture f;f.Grab();
    std::memcpy(replacement,f.a.ragdoll,sizeof(replacement));replacement[8+20*10]=0;
    Put(modifier,0x308,reinterpret_cast<std::uintptr_t>(replacement));Put(f.a.actor,0x84,reinterpret_cast<std::uintptr_t>(modifier));
    f.Step();assert(BodyGrab::OwnedMask()==1&&!f.a.PinActive(10)&&replacement[8+20*10]);
    assert(BodyGrab::Snapshot().physicsRecoveries==1);
    f.frame.hands[0].down=false;f.Step();assert(!replacement[8+20*10]&&!BodyGrab::OwnedMask());
}
void NativeCrimeQuery(){
    Fixture f;f.Grab();Put(f.player,0x3D4,777u);Put(f.player,0x3D8,0x40u);Put(f.player,0xB64,0x4000u);
    const auto query=[&](unsigned ref,unsigned now){return BodyDisposal::QueryDragged(0xabcdef01,ref,now);};
    assert(!BodyDisposal::originalDragged(0xabcdef01,111)); // Real native code: no drag owner.
    unsigned char saved[sizeof(f.player)];std::memcpy(saved,f.player,sizeof(saved));
    assert(query(111,f.frame.tick)&&BodyDisposal::CrimeSnapshot().bodyRef==111);
    assert(!query(222,f.frame.tick)&&!query(0,f.frame.tick)&&!query(999,f.frame.tick));
    assert(!query(111,f.frame.tick+101)); // Stale tracking.
    BodyDisposal::currentPlayer=f.frame.player+4;assert(!query(111,f.frame.tick));BodyDisposal::currentPlayer=f.frame.player;
    f.a.PinActive(10)=0;assert(!query(111,f.frame.tick));f.a.PinActive(10)=1;
    f.a.exists=false;assert(!query(111,f.frame.tick));f.a.exists=true;
    assert(std::memcmp(saved,f.player,sizeof(saved))==0&&f.a.PinActive(10)); // No fake ladder/drag state.
    f.frame.hands[0].down=false;f.Step();assert(!query(111,f.frame.tick));
    Put(f.a.actor,0x91C,f.frame.player);
    assert(BodyDisposal::originalDragged(0xabcdef01,111)&&query(111,f.frame.tick)); // Preserve real native dragging.
    Put(f.a.actor,0x91C,std::uintptr_t(0));
    f.Grab();f.frame.focused=false;f.Step();assert(!query(111,f.frame.tick));
    f.frame.focused=true;f.frame.hands[0].down=false;f.Step();
    f.frame.hands[1].valid=f.frame.hands[1].available=true;f.Step();f.frame.hands[1].down=true;f.Step();
    assert(BodyGrab::OwnedMask()==2&&query(111,f.frame.tick));
    f.frame.hands[0].down=true;f.a.SetPoint(11,-20,0,0);f.Step();assert(BodyGrab::OwnedMask()==3);
    f.frame.hands[1].down=false;f.Step();assert(query(111,f.frame.tick));
    f.frame.hands[0].down=false;f.Step();assert(!query(111,f.frame.tick));
    f.frame.hands[0].position[0]=200;f.frame.hands[0].down=true;f.Step();
    f.frame.hands[1].down=true;f.Step();
    assert(BodyGrab::OwnedMask()==3&&query(111,f.frame.tick)&&query(222,f.frame.tick));
    f.frame.hands[0].down=false;f.Step();assert(query(111,f.frame.tick)&&!query(222,f.frame.tick));
}


}
void PreviewWithoutMutation(){Fixture f;BodyGrab::Hint hint{};
    assert(BodyGrab::Preview(f.frame,hint)&&hint.ref==111);
    assert(pinCalls==0&&activateCalls==0&&!BodyGrab::OwnedMask());
    Put(f.a.actor,0xA3C,static_cast<unsigned char>(0x1C));
    assert(BodyGrab::Preview(f.frame,hint)&&!hint.clothes); // flags do not imply usable outfit
    f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    disposalOwner=f.a.actor;Put(f.a.table,0x100,reinterpret_cast<std::uintptr_t>(f.exe)+0xE6FC0);
    Put(f.action,0x24,reinterpret_cast<std::uintptr_t>(f.a.actor));Put(f.action,0x30,4u);
    assert(BodyGrab::Preview(f.frame,hint)&&hint.clothes);
    rangeAllowed=false;assert(BodyGrab::Preview(f.frame,hint)&&!hint.clothes);rangeAllowed=true;
    Put(f.action,0x48,1u);assert(BodyGrab::Preview(f.frame,hint)&&!hint.clothes);Put(f.action,0x48,0u);
    Put(f.a.actor,0xA3C,static_cast<unsigned char>(0x14));
    assert(BodyGrab::Preview(f.frame,hint)&&!hint.clothes);
    f.frame.focused=false;assert(!BodyGrab::Preview(f.frame,hint));
}
void ContextDestinationAndDoor(){Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    Put(f.container,4,reinterpret_cast<std::uintptr_t>(f.b.geometry));
    const float destination[3]{15,20,30};Put(f.b.geometry,0x24,destination);
    assert(BodyDisposal::Available(f.frame.player,111));BodyDisposal::Target hint{};
    NativeContextActions::Entry prompt{},menu{};
    assert(BodyDisposal::DestinationHint(f.frame.player,111,hint,&prompt)&&hint.ref==333);
    assert(BodyDisposal::MenuAction(f.frame.player,111,menu)&&prompt.command==menu.command&&
           prompt.owner==menu.owner&&!std::wcscmp(prompt.caption,menu.caption));
    assert(hint.position[0]==15&&hint.position[1]==20&&hint.position[2]==30);
    assert(!BodyDisposal::DestinationHint(f.frame.player,222,hint));
    Put(f.action,0x30,2u);float hand[3]{};
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.ref==333&&!hint.close);
    assert(BodyDisposal::TargetAvailable(f.frame.player,0x1234,hint)&&doorCalls==0&&directCalls==0);
    f.Grab();assert(BodyDisposal::UseNearby(f.frame.player,0x1234,hand)&&doorCalls==1&&directCalls==0&&BodyGrab::OwnedMask()==1);
    const auto beforeTalk=dispatchCalls;Put(f.action,0x30,5u);
    assert(BodyDisposal::UseNearby(f.frame.player,0x1234,hand)&&dispatchCalls==beforeTalk+1);
    unsigned talkCommand=0;std::memcpy(&talkCommand,f.player+0x828,4);assert(talkCommand==18);
    --directCalls; // Keep the following existing action-count assertions local.
    BodyDisposal::originalRunAction=MockRun;BodyDisposal::manualTraversal=true;Put(f.action,0x30,13u);
    BodyDisposal::RunAction(f.action,nullptr,0x1234);assert(directCalls==0);
    assert(BodyDisposal::UseNearby(f.frame.player,0x1234,hand)&&directCalls==1);
    Put(f.action,0x30,3u);assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.close);
    assert(BodyDisposal::UseNearby(f.frame.player,0x1234,hand)&&doorCalls==2&&directCalls==1);
    Put(f.action,0x30,29u);Put(f.action,0x34,static_cast<unsigned short>(0x80));
    const auto base=reinterpret_cast<std::uintptr_t>(f.exe);Put(f.exe,0x380000+0x120,base+0xE7770);
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&!hint.close&&hint.action==2);
    assert(BodyDisposal::UseNearby(f.frame.player,0x1234,hand)&&doorCalls==3&&doorMessage==0&&directCalls==1);
    doorState=4;assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.close&&hint.action==3);
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,hint)&&doorCalls==4&&directCalls==1);
    Put(f.action,0x30,4u); // An outfit pile has no actor/ragdoll flags.
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.nativeAction==4);
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint,85,4)&&hint.action==4);
    assert(BodyDisposal::UseNearby(f.frame.player,0x1234,hand,85,4)&&directCalls==2);
    // Clothing hidden under an actor need not be present in its near table.
    ClothesWorld::cache.Begin(47,1);ClothesWorld::cache.Observe(333);
    Put(f.block,0x10,111u);
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint,85,4)&&hint.ref==333);
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,hint)&&directCalls==3);
    rangeAllowed=false;assert(!BodyDisposal::Nearby(f.frame.player,hand,hint,85,4));rangeAllowed=true;
    ClothesWorld::cache.Begin(48,2);
    assert(!BodyDisposal::Nearby(f.frame.player,hand,hint,85,4));
    Put(f.block,0x10,333u);
    for(unsigned type:{5u,6u,7u,41u}){Put(f.action,0x30,type);
        assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.ref==333&&hint.action==type);}

    Put(f.action,0x30,26u);Put(f.player,0x3A8,0u);
    assert(!BodyDisposal::Nearby(f.frame.player,hand,hint));
    Put(f.player,0x3A8,777u);assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.action==26&&hint.nativeAction==26);
    const auto stores=directCalls;assert(BodyDisposal::UseTarget(f.frame.player,0x1234,hint)&&directCalls==stores+1);
    Put(f.player,0x3A8,0u);assert(!BodyDisposal::UseTarget(f.frame.player,0x1234,hint));
    Put(f.action,0x30,36u);assert(!BodyDisposal::Nearby(f.frame.player,hand,hint));
    Put(f.player,0x3A8,777u);
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.action==36&&hint.nativeAction==36&&hint.event==reinterpret_cast<std::uintptr_t>(f.action));
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,hint)&&directCalls==stores+2);
    Put(f.action,0x48,1u);assert(!BodyDisposal::UseTarget(f.frame.player,0x1234,hint));Put(f.action,0x48,0u);
    disposalComponent=f.component;
    Put(f.component,0,base+0x38A714);Put(f.component,0x24,reinterpret_cast<std::uintptr_t>(f.container));
    Put(f.component,0x38,1u);Put(f.action,0x30,6u);Put(f.action,0x34,static_cast<unsigned short>(0x862));
    assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.ref==333&&!hint.close);
    Put(f.component,0x38,0u);Put(f.action,0x34,static_cast<unsigned short>(0x863));assert(BodyDisposal::Nearby(f.frame.player,hand,hint)&&hint.close);
    Put(f.component,0x38,3u);assert(!BodyDisposal::Nearby(f.frame.player,hand,hint));Put(f.component,0x38,0u);
    rangeAllowed=false;assert(!BodyDisposal::Nearby(f.frame.player,hand,hint));rangeAllowed=true;
    Put(f.action,0x48,1u);assert(!BodyDisposal::Nearby(f.frame.player,hand,hint));
    Put(f.action,0x48,0u);Put(f.container,4,std::uintptr_t(0));assert(!BodyDisposal::DestinationHint(f.frame.player,111,hint));
}
void LockedDoorDispatchesPickLock(){
    Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    Put(f.container,4,reinterpret_cast<std::uintptr_t>(f.b.geometry));Put(f.action,0x30,29u);
    const auto base=reinterpret_cast<std::uintptr_t>(f.exe);Put(f.exe,0x380000+0x120,base+0xE7770);
    const float hand[3]{};BodyDisposal::Target target{};
    assert(BodyDisposal::Nearby(f.frame.player,hand,target));
    doorMappedOverride=6;const auto before=dispatchCalls,doors=doorCalls;
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,target));
    unsigned command=0;std::memcpy(&command,f.player+0x828,4);
    assert(command==6&&dispatchCalls==before+1&&doorCalls==doors);
    doorMappedOverride=0;
}
void LidActionsSelectExactVisibleEvent(){
    Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    const auto base=reinterpret_cast<std::uintptr_t>(f.exe);const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
    unsigned char second[0x100]{},events[8]{},system[8]{},pool[20]{},serials[2]{},objects[4]{};
    std::memcpy(second,f.action,sizeof(second));alternateAction=second;
    Put(f.container,4,ptr(f.b.geometry));Put(f.container,8,ptr(events));
    Put(events,2,std::uint8_t(2));const std::uint8_t id[3]{1,0,0};Put(events,3,id);
    Put(f.exe,0x4BA0B8,ptr(system));Put(system,4,ptr(pool));Put(pool,4,4u);Put(pool,8,1u);
    Put(pool,12,ptr(objects));Put(pool,16,ptr(serials));Put(objects,0,ptr(second));
    disposalComponent=f.component;Put(f.component,0,base+0x38A714);Put(f.component,0x24,ptr(f.container));Put(f.component,0x38,0u);
    Put(f.action,0x30,6u);Put(f.action,0x34,std::uint16_t(0x862));Put(f.action,0x48,1u);
    Put(second,0x30,6u);Put(second,0x34,std::uint16_t(0x863));Put(second,0x48,0u);
    const float hand[3]{};BodyDisposal::Target target{};
    assert(BodyDisposal::Nearby(f.frame.player,hand,target)&&target.close&&target.action==3&&target.event==ptr(second));
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,target)&&lastRunAction==second);
    Put(second,0x48,1u);Put(f.action,0x48,0u);Put(f.component,0x38,1u);
    assert(!BodyDisposal::UseTarget(f.frame.player,0x1234,target)); // no stale close command after state change
    assert(BodyDisposal::Nearby(f.frame.player,hand,target)&&!target.close&&target.action==2&&target.event==ptr(f.action));
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,target)&&lastRunAction==f.action);
    alternateAction=nullptr;disposalComponent=nullptr;
}
void SyntheticLidHasNoSeparateZAction(){
    Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);lidCalls=0;
    const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
    Put(f.container,4,ptr(f.b.geometry));Put(f.action,0x30,30u);
    disposalComponent=f.component;Put(f.component,0,ptr(f.exe)+0x38A714);Put(f.component,0x24,ptr(f.container));
    Put(f.component,0x38,0u);const float hand[3]{};BodyDisposal::Target t{};
    assert(BodyDisposal::Nearby(f.frame.player,hand,t)&&t.action==3&&t.nativeAction==BodyDisposal::LidAction);
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,t)&&lidCalls==1);
    assert(!BodyDisposal::Nearby(f.frame.player,hand,t)); // Closing animation owns it.
    Put(f.component,0x38,1u);Put(f.component,0x44,1u); // Occupied containers still reopen.
    assert(BodyDisposal::Nearby(f.frame.player,hand,t)&&t.action==2);
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,t)&&lidCalls==2);
    assert(!BodyDisposal::UseTarget(f.frame.player,0x1234,t));
}
void GroundOutfitUsesVrPermission(){
    Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    const auto base=reinterpret_cast<std::uintptr_t>(f.exe);
    Put(f.container,0,base+0x3886B4);Put(f.exe,0x3886B4+0x100,base+0xE6FC0);
    Put(f.player,4,reinterpret_cast<std::uintptr_t>(f.a.geometry));Put(f.player,0xFD0,reinterpret_cast<std::uintptr_t>(f.a.actor));
    Put(f.container,4,reinterpret_cast<std::uintptr_t>(f.b.geometry));Put(f.action,0x30,4u);
    rangeAllowed=false;clothesAllowed=true;clothesCalls=0;float hand[3]{};BodyDisposal::Target target{};
    assert(BodyDisposal::Nearby(f.frame.player,hand,target,85,4));
    assert(BodyDisposal::UseTarget(f.frame.player,0x1234,target)&&clothesCalls==1&&directCalls==0);
    clothesAllowed=false;assert(!BodyDisposal::UseTarget(f.frame.player,0x1234,target));clothesAllowed=true;
    Put(f.action,0x48,1u);assert(!BodyDisposal::Nearby(f.frame.player,hand,target,85,4));Put(f.action,0x48,0u);
    const float distantPoint[]{300,0,0};Put(f.b.geometry,0x24,distantPoint);assert(!BodyDisposal::UsableAction(f.frame.player,reinterpret_cast<std::uintptr_t>(f.container),4));
    rangeAllowed=true;
}
void SelectedHatchWithoutDesktopWidget(){
    Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};const auto base=ptr(f.exe);
    Jump(f.exe,0xE5BC0,reinterpret_cast<void*>(&MockRef));Put(f.action,0x30,32u);
    Put(f.player,0x828,32u);Put(f.player,0x82C,ptr(f.container));Put(f.player,0x830,ptr(f.action));Put(f.player,0x850,61u);
    const char caption[]="CLIMB HATCH";Put(f.player,0x854+32*12,ptr(const_cast<char*>(caption)));
    Put(f.exe,0x21759C+32*4,base+0x2174D0);const unsigned char leaf[]{0xB8,32,0,0,0,0x5F,0x83,0xC4,8,0xC2,12,0};
    Put(f.exe,0x2174D0,leaf);Put(f.exe,0x2171FC+32-8,static_cast<unsigned char>(1));
    Put(f.container,4,ptr(f.b.geometry));const float ceiling[]{0,233,0};Put(f.b.geometry,0x24,ceiling);
    const float eye[]{0,170,0};BodyDisposal::Target target{};NativeContextActions::Entry entry{};
    assert(BodyDisposal::ContextHint(f.frame.player,eye,275,target,entry)&&target.ref==333&&target.nativeAction==32&&entry.command==32);
    assert(BodyDisposal::TargetAvailable(f.frame.player,0x1234,target));
    Put(f.player,0x828,0u);Put(f.player,0x830,std::uintptr_t(0));
    assert(BodyDisposal::ContextHint(f.frame.player,eye,275,target,entry)&&entry.command==32&&target.event==ptr(f.action));
    Put(f.action,0x48,1u);assert(!BodyDisposal::ContextHint(f.frame.player,eye,275,target,entry));Put(f.action,0x48,0u);
    rangeAllowed=false;assert(!BodyDisposal::ContextHint(f.frame.player,eye,275,target,entry));
}
void VerifiedNativeEventFallbacks(){
    Fixture f;f.Disposal();BodyDisposal::Configure(true,f.frame.player);
    const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
    Jump(f.exe,0xE5BC0,reinterpret_cast<void*>(&MockRef));
    Put(f.action,0x30,4u);clothesCalls=outfitEventCalls=0;
    std::uintptr_t playerTable=0;std::memcpy(&playerTable,f.player,4);Put(reinterpret_cast<void*>(playerTable),0x3D0,ptr(f.exe)+0x2036A0);
    Jump(f.exe,0x2036A0,reinterpret_cast<void*>(&MockOutfitEvent));
    assert(BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container),ptr(f.action),17)&&outfitEventCalls==1&&!clothesCalls);
    Put(f.action,0x48,1u);assert(!BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container),ptr(f.action),17));Put(f.action,0x48,0u);
    Put(f.action,0x30,6u);directCalls=0;
    // Missing message/receiver would recurse OperateObject -> RunMultiple.
    assert(!BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container),ptr(f.action),44)&&!directCalls);
    Put(f.action,0x34,static_cast<unsigned short>(0xA16));Put(f.action,0x38,333u);
    assert(BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container),ptr(f.action),44)&&directCalls==1);
    Put(f.action,0x38,999u);assert(!BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container),ptr(f.action),44)&&directCalls==1);
    Put(f.action,0x38,333u);rangeAllowed=false;
    assert(!BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container),ptr(f.action),44));
    rangeAllowed=true;assert(!BodyDisposal::ExecuteEventFallback(f.frame.player,ptr(f.container)+4,ptr(f.action),44));
}
void DenseBodyPreviewIsBoundedAndGripIsFresh(){
    Fixture f;std::vector<ActorMemory> extras(126);const auto ptr=[](void* p){return reinterpret_cast<std::uintptr_t>(p);};
    Put(f.a.actor,0x5E2,static_cast<unsigned char>(1));Put(f.b.actor,0x5E2,static_cast<unsigned char>(1));
    for(unsigned i=0;i<extras.size();++i){auto& actor=extras[i];actor.Init(ptr(f.exe),1000+i);
        Put(actor.actor,0x5E2,static_cast<unsigned char>(1));actors[i+2]=&actor;Put(f.data,0xC+(i+2)*4,ptr(actor.actor));}
    auto& target=extras.back();Put(target.actor,0x5E2,static_cast<unsigned char>(2));Put(f.data,8,128u);
    BodyGrab::Hint hint{};auto before=BodyGrab::Snapshot();
    assert(!BodyGrab::Preview(f.frame,hint));auto first=BodyGrab::Snapshot();
    assert(first.previewActors-before.previewActors==32&&first.physicsInspections==before.physicsInspections);
    f.frame.hands[1]=f.frame.hands[0]; // The same slice covers both palms.
    assert(!BodyGrab::Preview(f.frame,hint)&&BodyGrab::Snapshot().previewActors==first.previewActors);
    for(unsigned i=0;i<3;++i){f.frame.tick+=10;BodyGrab::Preview(f.frame,hint);}
    assert(hint.ref==target.ref&&!pinCalls&&!activateCalls);
    assert(BodyGrab::Snapshot().previewActors-before.previewActors==128);
    // Cached positions never grant ownership or survive state/scene changes.
    Put(target.actor,0x5E2,static_cast<unsigned char>(1));assert(!BodyGrab::Preview(f.frame,hint));
    Put(target.actor,0x5E2,static_cast<unsigned char>(2));++f.frame.generation;++f.frame.tick;
    assert(!BodyGrab::Preview(f.frame,hint));
    // A real press finds the last actor immediately, even before discovery
    // reaches it. A displaced root never overrides a fresh reachable limb.
    const float farRoot[3]{5000,0,0};Put(target.geometry,0x24,farRoot);
    f.frame.hands[1].available=false;f.Grab();assert(BodyGrab::Snapshot().actorRefs[0]==target.ref);
    f.frame.hands[0].down=false;f.Step();target.exists=false;
    f.frame.hands[0].down=true;f.Step();assert(!BodyGrab::OwnedMask());
    target.exists=true;f.Grab();assert(BodyGrab::Snapshot().actorRefs[0]==target.ref);
    f.frame.hands[0].down=false;f.Step();for(unsigned i=2;i<128;++i)actors[i]=nullptr;
}
void ContactsForOffworldBody(){
    using namespace BodyGrab;
    static unsigned updates=0,clears=0;
    struct Native {
        static void __attribute__((thiscall)) Update(void*){++updates;}
        static void __attribute__((thiscall)) Clear(void*){++clears;}
    };
    updateTouch=Native::Update;
    clearTouch=Native::Clear;
    TouchLocator body{},deck{};
    for(auto* locator:{&body,&deck})locator->basis[2]=locator->basis[4]=locator->basis[6]=1;
    body.flags=0x44000;
    body.center[0]=-155.56743f;body.center[1]=-357.2f;body.center[2]=2350.0469f;
    body.parent=&deck;
    UpdateWorldTouch(&body,nullptr);
    assert(updates==1&&clears==0);
    deck.position[1]=-1000000;
    UpdateWorldTouch(&body,nullptr); // Exact invalid parent-space center from the Mississippi dump.
    assert(updates==1&&clears==1&&body.parent==&deck&&body.flags==0x44000);
    body.flags|=0x200000;
    UpdateWorldTouch(&body,nullptr);
    assert(updates==2&&clears==1); // Existing native collision-disabled path.
    body.flags=0x44000;body.parent=nullptr;body.center[1]=-1000000;
    UpdateWorldTouch(&body,nullptr);
    assert(updates==2&&clears==2);
    body.center[1]=0;
    UpdateWorldTouch(&body,nullptr);
    assert(updates==3&&clears==2);
    updateTouch=clearTouch=nullptr;
}
int main(){
    ContactsForOffworldBody();
    {TraversalWorld::Cache cache;cache.Begin(1,1);for(unsigned ref=1;ref<=130;++ref)cache.Observe(ref);
     assert(cache.count==128);bool recent=false;for(unsigned i=0;i<128;++i)recent=recent||cache.refs[i]==130;assert(recent);
     cache.Begin(2,1);assert(!cache.count);}
DenseBodyPreviewIsBoundedAndGripIsFresh();SelectedHatchWithoutDesktopWidget();VerifiedNativeEventFallbacks();SyntheticLidHasNoSeparateZAction();LockedDoorDispatchesPickLock();LidActionsSelectExactVisibleEvent();GroundOutfitUsesVrPermission();ContextDestinationAndDoor();PreviewWithoutMutation();HoldAndRelease();GatesAndRearm();CandidateGuards();StandingReach();SleepingBodies();NativeOwnershipAndLifecycle();BothHands();HandAttachment();VisibleGripUsesActualEndpoint();RenderGripUsesExactSolverStep();StrainAndPoseGap();WalkingAndPhysicsRefresh();TimeDiscontinuity();SolverRebuildAndRelease();DisposeHeldBody();NativeDragGate();BodyContainerKinds();ExtendedReachAndTwoHandDisposal();SleepRecoveryAndExtremities();RailDisposal();ReplacementPhysics();NativeCrimeQuery();
    std::puts("Body grip: native ABI guards, smooth hand attachment, speed/time limits, release/rearm, pin ownership and scene identity PASS");}
