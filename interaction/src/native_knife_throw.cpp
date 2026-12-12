#include "../../src/runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include <cwchar>
#include "../../src/native_hook_batch.hpp"
#include "native_knife_throw.hpp"
#include "item_policy.hpp"
#include "throw_witness_logic.hpp"

static_assert(sizeof(void*)==4,"Native knife adapter requires x86");
namespace NativeKnifeThrow { namespace {
using UpdateFn=void(__thiscall*)(void*);
using SetPosFn=void(__thiscall*)(void*,const float*);
using CreateFn=void*(__thiscall*)(void*,const char*);
using ResolveFn=void*(__cdecl*)(std::uint32_t);
using PoseFn=void(__thiscall*)(void*,float*);
using TemplateFn=void*(__thiscall*)(void*);
using TypeFn=int(__thiscall*)(void*);
using ItemTypeFn=int(__cdecl*)(void*);
using AttachFn=bool(__thiscall*)(void*,void*,unsigned,const float*,const float*);
using PerceiveFn=void(__thiscall*)(void*,unsigned,void*);
PerceiveFn originalPerceive=nullptr;
using ThrowQueryFn=bool(__cdecl*)();
ThrowQueryFn originalThrowQuery=nullptr;
using ActorEventFn=unsigned(__thiscall*)(void*,unsigned,void*);
ActorEventFn originalActorEvent=nullptr;
std::atomic<bool> eyewitnessEnabled{true};
std::atomic<unsigned long> eyewitnessReleases{0},eyewitnessCaptured{0},eyewitnessHits{0},eyewitnessConfirmed{0},eyewitnessSignals{0},eyewitnessOccluded{0};
std::atomic<unsigned> eyewitnessLastRef{0};
std::atomic<unsigned long> identityAccepted{0},identityRetries{0},identityUnconfirmed{0},identityUnavailable{0};
std::atomic<unsigned> identityLastVictim{0};
AttachFn originalAttach=nullptr;
std::uintptr_t executable=0;
UpdateFn originalUpdate=nullptr;
UpdateFn originalFlags=nullptr;
SetPosFn originalPosition=nullptr;
bool installed=false;
std::atomic<DWORD> thread{0};
std::atomic<unsigned long> started{0},rejected{0},updates{0},caught{0};
std::atomic<unsigned long> attachments{0},deferredAttachments{0},recoveredAttachments{0},witnessSnapshots{0},witnessSignals{0};
std::atomic<unsigned> lastRecoveryFailure{0},lastWatcherCount{0};
std::atomic<unsigned long> perceptionWindows{0},perceptionObserved{0};
std::atomic<unsigned> lastPerceptionEvent{0};
std::atomic<unsigned long> flagBuilds{0},flagWindows{0},perceptionCalls{0};
std::atomic<unsigned long> throwQueryCalls{0},throwQueryNative{0},throwQueryPhysical{0};
std::wstring tracePath;
unsigned traceCount=0;
void Trace(const char* format,...){
    if(tracePath.empty()||traceCount>=256)return;
    if(auto* file=RuntimePaths::OpenLog(tracePath)){
        ++traceCount;std::fprintf(file,"pid=%lu tick=%lu ",GetCurrentProcessId(),GetTickCount());
        va_list args;va_start(args,format);std::vfprintf(file,format,args);va_end(args);std::fputs("\n",file);std::fclose(file);
    }
}
struct Watcher {unsigned ref=0;std::uintptr_t object=0,table=0;};
struct ReleaseWatch {std::uintptr_t item=0,player=0,data=0,root=0;unsigned ref=0,playerRef=0,tick=0,count=0;Watcher watchers[64]{};} releaseWatch[2];
unsigned watchCursor=0;
struct PendingAssault {
    Assault receipt{};unsigned checked=0;bool active=false;float victimAtImpact[3]{};
    bool identified=false;unsigned identifiedTick=0,lastSent=0;float lastSeen[3]{};
} pendingAssaults[16];
unsigned assaultCursor=0;
struct Flight {
    std::uintptr_t object=0,controller=0,player=0,data=0,root=0;
    std::uint32_t ref=0,playerRef=0;
    float velocity[3]{},gravity=0;
    float point[3]{};
    ThrowWitnessLogic::Ticket witnesses{};
    ThrowWitnessLogic::Observer confirmed[ThrowWitnessLogic::Capacity]{};
    unsigned confirmedCount=0;bool impactPending=false;
    float impactPoint[3]{};
    float releasePosition[3]{};unsigned releaseDisguise=0;
} flights[8];
struct Receipt {
    std::uintptr_t object=0,data=0,player=0,root=0,actor=0,model=0;
    std::uint32_t ref=0,playerRef=0,templateRef=0,actorRef=0;
    unsigned bone=0;
} receipts[64];
unsigned receiptCursor=0;
struct ThrowNotice {Receipt receipt{};DWORD tick=0;} throwNotice;
struct Override { std::uintptr_t object=0;float point[3]{},origin[3]{}; };
thread_local Override positionOverride{};
bool Read(std::uintptr_t address,void* output,SIZE_T size){
    SIZE_T read=0;
    return address&&address+size>=address&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<void*>(address),output,size,&read)&&read==size;
}
template<class T> bool Read(std::uintptr_t address,T& value){return Read(address,&value,sizeof(value));}
bool Slot(std::uintptr_t object,unsigned slot,std::uintptr_t rva){
    std::uintptr_t table=0,entry=0;
    return Read(object,table)&&Read(table+slot,entry)&&entry==GameAddress::At(executable,rva);
}
bool Signature(std::uintptr_t rva,const char* hex){
    for(unsigned i=0;hex[2*i];++i){unsigned byte=0;unsigned char actual=0;
        auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
        byte=(digit(hex[2*i])<<4)|digit(hex[2*i+1]);
        if(!Read(GameAddress::At(executable,rva)+i,actual)||unsigned(actual)!=GameSignature::Byte(rva+i,byte))return false;
    }return true;
}
bool Finite(const float value[3]){
    for(unsigned a=0;a<3;++a)if(!std::isfinite(value[a])||std::fabs(value[a])>1e8f)return false;
    return true;
}
bool SubjectPoint(std::uintptr_t subject,float point[3]){
    std::uintptr_t table=0,fn=0;
    // The native sight manager calls virtual+3F0. The hero overrides the base
    // actor getter; calling base638650 directly samples a different point.
    if(!Read(subject,table)||!Read(table+0x3F0,fn)||fn<executable+0x1000||fn>=executable+0x340000)return false;
    reinterpret_cast<PoseFn>(fn)(reinterpret_cast<void*>(subject),point);return Finite(point);
}
std::uintptr_t Resolve(std::uint32_t ref){
    return ref?reinterpret_cast<std::uintptr_t>(reinterpret_cast<ResolveFn>(GameAddress::At(executable,0xE5BE0))(ref)):0;
}
bool Current(const Flight& flight){
    std::uintptr_t parent=0;unsigned char stage=0;
    return flight.object&&Read(flight.controller+0x21,stage)&&stage>=1&&stage<=5&&Resolve(flight.ref)==flight.object&&
        Slot(flight.controller,0x6C,0x1BED90)&&Slot(flight.controller,0x80,0xE10A0)&&
        Read(flight.controller+0x24,parent)&&parent==flight.object;
}
bool Scene(std::uintptr_t& data,std::uintptr_t& player,std::uintptr_t& root,std::uintptr_t& sys){
    std::uintptr_t engine=0;
    return Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,player)&&player&&
        Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0x90,root)&&root;
}
bool Identity(const Receipt& value){
    std::uintptr_t data=0,player=0,root=0,sys=0;
    unsigned templ=0;
    return value.object&&Scene(data,player,root,sys)&&data==value.data&&player==value.player&&root==value.root&&
        Resolve(value.playerRef)==player&&Resolve(value.ref)==value.object&&
        Read(value.object+0x50,templ)&&templ==value.templateRef;
}
bool Live(const Receipt& value){
    unsigned owner=0,state=0;
    if(!Identity(value)||!Read(value.object+0x58,owner)||!Read(value.object+0x4C,state))return false;
    if(!owner&&state==1)return true;
    // An embedded item can belong to the struck actor. Accept only the exact
    // thrown REF in that actor's attachment list, never an equipped NPC item.
    const auto actor=owner?Resolve(owner):value.actor;std::uintptr_t model=0,geometry=0;unsigned flags=0,count=0;
    if(owner==value.playerRef||(!owner&&Resolve(value.actorRef)!=actor)||!Slot(actor,0x250,0x116520)||
       !Read(actor+0x84,model)||!Read(model+0x14,count)||count>12||
       !Read(value.object+4,geometry)||!Read(geometry+0x3C,flags)||!(flags&0x200000))return false;
    for(unsigned i=0;i<count;++i){unsigned ref=0;
        if(Read(model+0x18+i*0x38,ref)&&ref==value.ref)return true;
    }
    return false;
}
bool WitnessActor(std::uintptr_t actor){
    unsigned char state=0;float health=0;
    return Slot(actor,0x164,0x23EFA0)&&Slot(actor,0x250,0x116520)&&Slot(actor,0x3F0,0x238650)&&Slot(actor,0x3EC,0x10BBB0)&&
        Read(actor+0x5E2,state)&&state==1&&Read(actor+0x928,health)&&std::isfinite(health)&&health>0;
}
bool AssaultLive(const Assault& receipt){
    std::uintptr_t data=0,hero=0,root=0,sys=0,engine=0,model=0;unsigned char paused=1;
    return Scene(data,hero,root,sys)&&data==receipt.data&&hero==receipt.player&&root==receipt.root&&
        Resolve(receipt.playerRef)==hero&&Resolve(receipt.victimRef)==receipt.victim&&
        Read(receipt.victim+0x6C,model)&&model==receipt.model&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&
        Read(engine+0xBC,paused)&&!paused;
}
unsigned Disguise(std::uintptr_t player){
    std::uintptr_t outfit=0,table=0;
    if(Read(player+0xFD0,outfit)&&Read(outfit,table)&&table){
        const auto ref=reinterpret_cast<unsigned(__thiscall*)(void*)>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(outfit));
        if(Resolve(ref)==outfit)return ref;
    }
    return 0;
}
bool NearbySource(const Assault& receipt,const float source[3],const float victimAtImpact[3]){
    if(!Finite(source)||!Finite(victimAtImpact))return false;
    float distance=0,travel=0;
    for(unsigned a=0;a<3;++a){distance+=(source[a]-victimAtImpact[a])*(source[a]-victimAtImpact[a]);travel+=(source[a]-receipt.position[a])*(source[a]-receipt.position[a]);}
    // Native world units are centimetres. Merely seeing a distant bystander
    // after a silenced hit is not evidence that they threw the object.
    // Keep proximity anchored to this hit: a fleeing victim must not cancel
    // recognition of an attacker who stayed put. Current sight still decides
    // whether that victim can actually see the source after turning.
    return distance<=600.f*600.f&&travel<=300.f*300.f;
}
enum class IdentityAck {Unavailable,Waiting,Accepted};
IdentityAck ReadIdentity(const Assault& receipt){
    // Read the same ScriptC -> scheduled -> pair -> context -> descriptor
    // chain used by native549E73. Never change script data or priorities.
    if(!receipt.disguise||!Slot(receipt.victim,0x100,0xE6FC0))return IdentityAck::Unavailable;
    using Find=void*(__thiscall*)(void*,const char*);
    const auto component=reinterpret_cast<std::uintptr_t>(reinterpret_cast<Find>(GameAddress::At(executable,0xE6FC0))(
        reinterpret_cast<void*>(receipt.victim),"ScriptC"));
    std::uintptr_t owner=0,scheduled=0,pair=0,context=0,descriptor=0,data=0;unsigned ownerRef=0;
    if(!component||!Read(component+0x24,owner)||owner!=receipt.victim||!Read(component+0x28,scheduled)||!scheduled||
       !Read(scheduled+0x10,pair)||!pair||!Read(pair,context)||!context||!Read(context+8,ownerRef)||ownerRef!=receipt.victimRef||
       !Read(context+4,descriptor)||!descriptor||!Read(context,data)||!data)return IdentityAck::Unavailable;
    bool human=false;
    for(unsigned depth=0;descriptor&&depth<16;++depth){std::uintptr_t name=0;unsigned bytes=0;char label[sizeof("Alllevels_Human")]{};
        if(!Read(descriptor,name)||!name||!Read(descriptor+4,bytes))break;
        if(Read(name,label)&&std::memcmp(label,"Alllevels_Human",sizeof(label))==0){human=bytes==0x270;break;}
        std::uintptr_t parent=0;if(!Read(descriptor+0x10,parent)||parent==descriptor)break;descriptor=parent;
    }
    if(!human)return IdentityAck::Unavailable;
    unsigned kind=0,priority=0,reason=0,subject=0,disguise=0,rememberedSubject=0,rememberedDisguise=0;
    if(!Read(data+0x64,subject)||!Read(data+0x6C,disguise)||!Read(data+0x4C,rememberedSubject)||!Read(data+0x18,rememberedDisguise))
        return IdentityAck::Unavailable;
    if(!Read(data+0x50,kind)||!Read(data+0x68,priority)||!Read(data+0x74,reason))return IdentityAck::Unavailable;
    return (kind==1&&priority==4&&reason==7&&subject==receipt.playerRef&&disguise==receipt.disguise)||
        (rememberedSubject==receipt.playerRef&&rememberedDisguise==receipt.disguise)?IdentityAck::Accepted:IdentityAck::Waiting;
}
bool SendAssault(const Assault& receipt,ThrowWitnessLogic::Observer observer,const float source[3]){
    if(!AssaultLive(receipt)||Resolve(observer.ref)!=observer.object||!WitnessActor(observer.object)||
       !Slot(observer.object,0x120,0xE7770)||!Finite(source))return false;
    ThrowWitnessLogic::Perception p;p.subject=receipt.playerRef;p.disguise=receipt.disguise;
    std::memcpy(p.position,source,sizeof(p.position));std::uintptr_t sys=0;unsigned ticks=0;
    if(Read(GameAddress::At(executable,0x420820),sys)&&Read(sys+0x48,ticks))p.seconds=ticks*.001f;
    float position[3]{};reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(observer.object),position);
    if(!Finite(position))return false;float d=0;for(unsigned a=0;a<3;++a)d+=(position[a]-source[a])*(position[a]-source[a]);p.distance=std::sqrt(d);
    using Send=void(__thiscall*)(void*,unsigned,void*,void*);
    reinterpret_cast<Send>(GameAddress::At(executable,0xE7770))(reinterpret_cast<void*>(observer.object),0x91F,&p,nullptr);
    Trace("physical-assault observer=%u victim=%u source=%u kind=1 priority=4 reason=7",observer.ref,receipt.victimRef,receipt.playerRef);
    return true;
}
struct SightColi {float origin[3]{},delta[3]{},point[3]{},fraction=1;unsigned metadata[5]{},ref=0;
    float triangle[9]{};unsigned char enabled=1,pad[3]{};};
static_assert(sizeof(SightColi)==0x68);
bool Sight(const Flight& f,std::uintptr_t observer,std::uintptr_t,const float point[3],const float* eye=nullptr){
    if(!Finite(point)||!Slot(f.root,0x264,0xFD330))return false;
    SightColi ray{};
    if(eye)std::memcpy(ray.origin,eye,sizeof(ray.origin));
    else reinterpret_cast<PoseFn>(GameAddress::At(executable,0x238650))(reinterpret_cast<void*>(observer),ray.origin);
    if(!Finite(ray.origin))return false;
    float length=0;for(unsigned a=0;a<3;++a){ray.delta[a]=point[a]-ray.origin[a];length+=ray.delta[a]*ray.delta[a];}
    length=std::sqrt(length);if(!std::isfinite(length))return false;if(length<1)return true;
    // Mirror native sight at52FB63: world vision mask10, raw eye-to-subject
    // segment, no physics-bit edits. A physical item/actor collision (mask2)
    // must not veto the game's own positive visual observation.
    using Cast=bool(__thiscall*)(void*,SightColi*,int,int,int,bool,bool);
    const bool collided=reinterpret_cast<Cast>(GameAddress::At(executable,0xFD330))(reinterpret_cast<void*>(f.root),&ray,0,0x10,-1,true,true);
    if(collided)++eyewitnessOccluded;return !collided;
}
bool VictimSeesSource(const Assault& receipt,std::uintptr_t item=0){
    std::uintptr_t manager=0;unsigned rows=0;float scale=0;
    if(!Read(GameAddress::At(executable,0x59CE64),manager)||!Read(manager+0x40,rows)||rows>200||!Read(manager+0x30,scale)||
       !std::isfinite(scale)||scale<=0)return false;
    float target[3]{};
    if(!SubjectPoint(receipt.player,target))return false;
    Flight flight;flight.player=receipt.player;flight.root=receipt.root;flight.object=item;
    for(unsigned j=0;j<rows;++j){const auto row=manager+0x4080+j*0x128;std::uintptr_t actor=0;unsigned char disabled=1;
        if(!Read(row,actor)||actor!=receipt.victim)continue;
        float range=0,horizontal=0,vertical=0,eye[3]{},forward[3]{};
        if(!Read(row+4,disabled)||disabled||!Read(row+0xC,range)||!Read(row+0x10,horizontal)||!Read(row+0x14,vertical))return false;
        using View=void(__thiscall*)(void*,float*,float*);
        reinterpret_cast<View>(GameAddress::At(executable,0x10BBB0))(reinterpret_cast<void*>(actor),eye,forward);
        return ThrowWitnessLogic::InView(eye,forward,target,range*scale,horizontal,vertical)&&
            Sight(flight,actor,receipt.player,target,eye);
    }
    return false;
}
unsigned Visible(const Flight& f,std::uintptr_t subject,const float point[3],ThrowWitnessLogic::Observer* out){
    std::uintptr_t manager=0;if(!Read(GameAddress::At(executable,0x59CE64),manager)||!manager)return 0;
    std::uintptr_t native[64]{};
    using Collect=unsigned(__thiscall*)(void*,void*,void**,unsigned);
    const auto count=reinterpret_cast<Collect>(GameAddress::At(executable,0x12DA50))(reinterpret_cast<void*>(manager),reinterpret_cast<void*>(subject),reinterpret_cast<void**>(native),64);
    if(count>64)return 0;unsigned found=0;
    for(unsigned i=0;i<count;++i){const auto object=native[i];
        if(object==subject||object==f.player||!WitnessActor(object)||!Sight(f,object,subject,point))continue;
        const auto ref=reinterpret_cast<unsigned(__thiscall*)(void*)>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
        if(!ref||Resolve(ref)!=object)continue;out[found++]={ref,object};}
    return found;
}
unsigned ImpactVisible(const Flight& f,std::uintptr_t victim,const float point[3],ThrowWitnessLogic::Observer* out){
    // Living NPCs need not be registered as sight SUBJECTS. Inspect only
    // release witnesses, using their native observer range/FOV and eye pose.
    std::uintptr_t manager=0;unsigned rows=0;float scale=0;
    if(!Read(GameAddress::At(executable,0x59CE64),manager)||!Read(manager+0x40,rows)||rows>200||!Read(manager+0x30,scale)||
       !std::isfinite(scale)||scale<=0)return 0;
    unsigned found=0;
    for(unsigned i=0;i<f.witnesses.count;++i){const auto o=f.witnesses.observers[i];
        if(Resolve(o.ref)!=o.object||o.object==victim||!WitnessActor(o.object))continue;
        for(unsigned j=0;j<rows;++j){const auto row=manager+0x4080+j*0x128;std::uintptr_t actor=0;unsigned char disabled=1;
            if(!Read(row,actor)||actor!=o.object)continue;
            float range=0,horizontal=0,vertical=0,eye[3]{},forward[3]{};
            if(!Read(row+4,disabled)||disabled||!Read(row+0xC,range)||!Read(row+0x10,horizontal)||!Read(row+0x14,vertical))break;
            using View=void(__thiscall*)(void*,float*,float*);
            reinterpret_cast<View>(GameAddress::At(executable,0x10BBB0))(reinterpret_cast<void*>(o.object),eye,forward);
            const bool cone=ThrowWitnessLogic::InView(eye,forward,point,range*scale,horizontal,vertical);
            Trace("eyewitness-impact-view observer=%u cone=%u range=%.2f hcos=%.3f vcos=%.3f",o.ref,cone?1u:0u,range*scale,horizontal,vertical);
            if(cone&&Sight(f,o.object,victim,point,eye))out[found++]=o;
            break;
        }
    }
    return found;
}
bool WitnessScene(const Flight& f){
    std::uintptr_t data=0,hero=0,root=0,sys=0,engine=0;unsigned char paused=1;
    if(!Scene(data,hero,root,sys)||data!=f.data||hero!=f.player||root!=f.root||Resolve(f.playerRef)!=hero||
       !Read(sys+GameLayout::SystemEngineOffset(),engine)||!Read(engine+0xBC,paused)||paused)return false;
    for(const auto& r:receipts)if(r.ref==f.ref&&r.object==f.object)return Live(r);
    return false;
}
unsigned __fastcall ActorEvent(void* actor,void*,unsigned id,void* packet){
    // Native ProjectileHit delivery is before script damage/death. Match the
    // exact native symbol, COLI actor and VR source; corpse hits never qualify.
    if(eyewitnessEnabled&&thread==GetCurrentThreadId()&&positionOverride.object&&packet){
        unsigned projectile=0,weapon=0,attacker=0,hitRef=0;std::uintptr_t coli=0;
        const auto at=reinterpret_cast<std::uintptr_t>(packet),victim=reinterpret_cast<std::uintptr_t>(actor);
        Read(at+8,weapon);Read(at+12,attacker);Read(at,coli);Read(coli+0x3C,hitRef);
        unsigned actorRef=0;float health=0;unsigned char state=0;
        if(Slot(victim,0x250,0x116520))actorRef=reinterpret_cast<unsigned(__thiscall*)(void*)>(GameAddress::At(executable,0xE5BC0))(actor);
        Read(victim+0x928,health);Read(victim+0x5E2,state);
        Trace("eyewitness-native-event id=%x actor=%u weapon=%u source=%u coliRef=%u hp=%.3f state=%u",id,actorRef,weapon,attacker,hitRef,health,static_cast<unsigned>(state));
        if(Read(GameAddress::At(executable,0x5B1270),projectile)&&projectile&&(id&0xffffu)==projectile&&WitnessActor(victim)&&
           Read(at+8,weapon)&&Read(at+12,attacker)&&Read(at,coli)&&coli&&Read(coli+0x3C,hitRef)&&Resolve(hitRef)==victim){
            for(auto& f:flights)if(f.object==positionOverride.object&&f.ref==weapon&&f.playerRef==attacker&&
                !f.witnesses.consumed&&WitnessScene(f)&&Read(coli+0x18,f.impactPoint,sizeof(f.impactPoint))&&Finite(f.impactPoint)){
                ThrowWitnessLogic::Observer seen[64]{};const auto count=ImpactVisible(f,victim,f.impactPoint,seen);
                f.confirmedCount=static_cast<unsigned>(f.witnesses.Confirm(f.root,GetTickCount(),hitRef,true,seen,count,f.confirmed));
                f.impactPending=true;++eyewitnessHits;eyewitnessConfirmed+=f.confirmedCount;
                Trace("eyewitness-hit item=%u victim=%u release=%u impact=%u confirmed=%u",weapon,hitRef,
                    static_cast<unsigned>(f.witnesses.count),count,f.confirmedCount);break;
            }
        }
    }
    return originalActorEvent(actor,id,packet);
}
void DispatchWitnesses(Flight& f){
    if(!f.impactPending)return;f.impactPending=false;
    if(!eyewitnessEnabled||!WitnessScene(f))return;
    ThrowWitnessLogic::Perception p{};p.subject=f.playerRef;
    // Report the identity/position seen at release, never a new hidden
    // position or a disguise the source changed into during flight.
    std::memcpy(p.position,f.releasePosition,sizeof(p.position));p.disguise=f.releaseDisguise;
    std::uintptr_t sys=0;unsigned ticks=0;
    if(!Finite(p.position))return;
    if(Read(GameAddress::At(executable,0x420820),sys)&&Read(sys+0x48,ticks))p.seconds=ticks*.001f;
    for(unsigned i=0;i<f.confirmedCount;++i){const auto o=f.confirmed[i];
        if(!WitnessScene(f))break;
        if(Resolve(o.ref)!=o.object||!WitnessActor(o.object)||!Slot(o.object,0x120,0xE7770))continue;
        float position[3]{};reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(o.object),position);
        if(!Finite(position))continue;float d=0;for(unsigned a=0;a<3;++a)d+=(position[a]-p.position[a])*(position[a]-p.position[a]);p.distance=std::sqrt(d);
        using Send=void(__thiscall*)(void*,unsigned,void*,void*);
        std::uintptr_t table=0,fn=0;if(!Read(o.object,table)||!Read(table+0x120,fn))continue;
        reinterpret_cast<Send>(fn)(reinterpret_cast<void*>(o.object),0x91F,&p,nullptr);
        ++eyewitnessSignals;eyewitnessLastRef=o.ref;
        Trace("eyewitness-attack observer=%u source=%u item=%u kind=1 priority=4 reason=7",o.ref,f.playerRef,f.ref);
    }
}
const ThrowNotice* ActiveNotice(){
    if(thread!=GetCurrentThreadId())return nullptr;
    std::uintptr_t system=0,engine=0;unsigned char paused=1;
    return GetTickCount()-throwNotice.tick<900&&Live(throwNotice.receipt)&&
        Read(GameAddress::At(executable,0x420820),system)&&system&&
        Read(system+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0xBC,paused)&&!paused?&throwNotice:nullptr;
}
bool __cdecl ThrowQuery(){
    ++throwQueryCalls;
    const bool native=originalThrowQuery();
    static thread_local bool wasNative=false;
    if(native){++throwQueryNative;if(!wasNative&&thread==GetCurrentThreadId())Trace("query-native true");wasNative=true;return true;}
    wasNative=false;
    // Read-only: native throw state does not identify a witnessed attack.
    return false;
}
void __fastcall BuildFlags(void* hero,void*){
    originalFlags(hero);++flagBuilds;
    // Preserve native flags, including real animated throws.
}
void __fastcall Perceive(void* actor,void*,unsigned event,void* packet){
    ++perceptionCalls;
    const auto* source=ActiveNotice();unsigned subject=0;
    const bool tracked=source&&packet&&Read(reinterpret_cast<std::uintptr_t>(packet),subject)&&subject==source->receipt.playerRef&&
        reinterpret_cast<std::uintptr_t>(actor)!=source->receipt.player&&Slot(reinterpret_cast<std::uintptr_t>(actor),0x250,0x116520);
    if(tracked){++perceptionWindows;lastPerceptionEvent=event;}
    unsigned observer=0,role=0;float hp=0;
    if(thread==GetCurrentThreadId()&&packet&&Slot(reinterpret_cast<std::uintptr_t>(actor),0x250,0x116520)){
        observer=reinterpret_cast<unsigned(__thiscall*)(void*)>(GameAddress::At(executable,0xE5BC0))(actor);
        Read(reinterpret_cast<std::uintptr_t>(actor)+0x900,role);Read(reinterpret_cast<std::uintptr_t>(actor)+0x928,hp);
        Read(reinterpret_cast<std::uintptr_t>(packet),subject);
    }
    // Observation only. The original decides detection and builds the packet.
    originalPerceive(actor,event,packet);
    if(tracked){
        unsigned observed=0;
        if(Read(reinterpret_cast<std::uintptr_t>(packet)+8,observed)&&(observed&0x04000000u))++perceptionObserved;
    }
    unsigned primary=0,extra=0;
    if(observer&&Read(reinterpret_cast<std::uintptr_t>(packet)+4,primary)&&Read(reinterpret_cast<std::uintptr_t>(packet)+8,extra)&&
       ((extra&0x04000000u)||tracked))Trace("perception observer=%u role=%u hp=%.3f event=%x subject=%u primary=%08x extra=%08x physical=%u",
           observer,role,hp,event,subject,primary,extra,tracked?1u:0u);
}
bool FindAttachment(Receipt& value);
Receipt* Recovery(std::uint32_t ref,std::uintptr_t object){
    if(!installed||!thread||thread!=GetCurrentThreadId())return nullptr;
    for(auto& value:receipts){
        if(value.ref==ref&&value.object==object){
            if(Live(value))return &value;
            std::uintptr_t geometry=0;unsigned flags=0;
            if(Identity(value)&&Read(object+4,geometry)&&Read(geometry+0x3C,flags)&&(flags&0x200000)&&
               FindAttachment(value)&&Live(value))return &value;
            // Ownership/state change precedes the delayed attachment callback.
            // Preserve the scene receipt through that gap; it is not a pickup.
            if(!Identity(value))value={};return nullptr;
        }
    }
    return nullptr;
}
bool Attachment(const Receipt& value){
    std::uintptr_t model=0,geometry=0;unsigned count=0,flags=0;
    if(!value.actor||Resolve(value.actorRef)!=value.actor||!Slot(value.actor,0x250,0x116520)||
       !Read(value.actor+0x84,model)||model!=value.model||!Read(model+0x14,count)||count>12||
       !Read(value.object+4,geometry)||!geometry||!Read(geometry+0x3C,flags)||!(flags&0x200000))return false;
    for(unsigned i=0;i<count;++i){unsigned ref=0,bone=0;
        if(Read(model+0x18+i*0x38,ref)&&ref==value.ref&&Read(model+0x1C+i*0x38,bone)&&bone==value.bone)return true;
    }
    return false;
}
bool FindAttachment(Receipt& value){
    unsigned actors=0;if(!Identity(value)||!Read(value.data+8,actors)||actors>512)return false;
    Receipt found{};unsigned matches=0;
    for(unsigned a=0;a<actors;++a){std::uintptr_t actor=0,model=0;unsigned count=0;
        if(!Read(value.data+0xC+a*4,actor)||!actor||actor==value.player||!Slot(actor,0x250,0x116520)||
           !Read(actor+0x84,model)||!model||!Read(model+0x14,count)||count>12)continue;
        for(unsigned i=0;i<count;++i){unsigned ref=0,bone=0;
            if(!Read(model+0x18+i*0x38,ref)||ref!=value.ref||!Read(model+0x1C+i*0x38,bone)||bone>=512)continue;
            found=value;found.actor=actor;found.model=model;found.bone=bone;
            using RefFn=unsigned(__thiscall*)(void*);
            found.actorRef=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(actor));
            if(!Attachment(found))return false;++matches;
        }
    }
    if(matches!=1)return false;value=found;++recoveredAttachments;return true;
}
bool __fastcall AttachImpact(void* actor,void*,void* geometry,unsigned bone,const float* mat,const float* pos){
    Receipt* receipt=nullptr;std::uintptr_t expected=0;
    // Living victims process ProjectileHit later, outside KnifeThrower::Update.
    // Match the durable exact locator/scene receipt, not the temporary flight override.
    if(thread==GetCurrentThreadId())for(auto& value:receipts)
        if(value.object&&Read(value.object+4,expected)&&expected==reinterpret_cast<std::uintptr_t>(geometry)&&Identity(value)){receipt=&value;break;}
    const bool result=originalAttach(actor,geometry,bone,mat,pos);
    if(result&&receipt&&Identity(*receipt)&&Slot(reinterpret_cast<std::uintptr_t>(actor),0x250,0x116520)){
        using RefFn=unsigned(__thiscall*)(void*);
        receipt->actor=reinterpret_cast<std::uintptr_t>(actor);
        receipt->actorRef=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(actor);
        Read(receipt->actor+0x84,receipt->model);receipt->bone=bone;
        ++attachments;if(!positionOverride.object)++deferredAttachments;
    }
    return result;
}
void NotifyThrow(const Flight& flight){
    // Same optional mission and nearby-actor notifications as 60F3AD..60F3E2.
    std::uintptr_t control=0,table=0,entry=0;
    if(Read(flight.data+0xA48,control)&&control&&Read(control,table)&&Read(table+0xB4,entry)&&
       entry>=GameAddress::At(executable,0x1000)&&entry<GameAddress::At(executable,0x350000)){
        using NotifyFn=void(__thiscall*)(void*,void*);
        reinterpret_cast<NotifyFn>(entry)(reinterpret_cast<void*>(control),reinterpret_cast<void*>(flight.object));
    }
    std::uintptr_t data=0,player=0,root=0,sys=0;
    if(!Scene(data,player,root,sys)||data!=flight.data||player!=flight.player||root!=flight.root||!Current(flight))return;
    for(auto& saved:releaseWatch)if(saved.item==flight.object&&saved.ref==flight.ref){
        const bool fresh=saved.data==data&&saved.root==root&&saved.player==player&&saved.playerRef==flight.playerRef&&GetTickCount()-saved.tick<=500;
        if(fresh&&saved.count){
            // Same recipients and payload as ItemWatch::Notify (5DC0A2..5DC0C1),
            // retained from immediately before the VR ownership transition.
            using SendFn=void(__cdecl*)(void*,unsigned,void*,unsigned);
            unsigned payload[]{flight.ref,1};
            for(unsigned i=0;i<saved.count;++i){const auto& watcher=saved.watchers[i];std::uintptr_t table=0;
                std::uintptr_t liveData=0,livePlayer=0,liveRoot=0,liveSys=0;
                if(!Scene(liveData,livePlayer,liveRoot,liveSys)||liveData!=flight.data||livePlayer!=flight.player||
                   liveRoot!=flight.root||Resolve(flight.ref)!=flight.object)break;
                if(Resolve(watcher.ref)!=watcher.object||!Read(watcher.object,table)||table!=watcher.table)continue;
                reinterpret_cast<SendFn>(GameAddress::At(executable,0x149B90))(reinterpret_cast<void*>(watcher.object),0x823,payload,watcher.ref);++witnessSignals;
            }
            saved={};return; // Do not notify the same native watcher twice.
        }
        saved={};break;
    }
    if(!Slot(flight.object,0x100,0xE6FC0))return;
    const auto watch=reinterpret_cast<std::uintptr_t>(reinterpret_cast<CreateFn>(GameAddress::At(executable,0xE6FC0))(
        reinterpret_cast<void*>(flight.object),"ItemWatch"));
    std::uintptr_t parent=0;
    if(watch&&Read(watch+0x24,parent)&&parent==flight.object)
        reinterpret_cast<UpdateFn>(GameAddress::At(executable,0x1DC060))(reinterpret_cast<void*>(watch));
}
__attribute__((noinline)) void __fastcall SetPosition(void* object,void*,const float* point){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    // This exact native call stores its endpoint on the stack and subsequently
    // reuses it for the collision segment. Updating both keeps damage/embedding
    // on the controller trajectory. Other SetPos calls, including impact snaps,
    // retain their original arguments.
    if(positionOverride.object==reinterpret_cast<std::uintptr_t>(object)){
        if(caller==GameAddress::At(executable,0x1BEE5A))
            std::memcpy(const_cast<float*>(point),positionOverride.point,sizeof(positionOverride.point));
        else if(caller==GameAddress::At(executable,0x1BF563)||caller==GameAddress::At(executable,0x1BF84A)||
                caller==GameAddress::At(executable,0x1BFA2E)){
            // Native impact and surface settling both use contact coordinates.
            // The last safe point is preferable to a contact from another room.
            const auto distance=[&](const float from[3]){
                return std::hypot(point[0]-from[0],point[1]-from[1],point[2]-from[2]);
            };
            if(!Finite(point)||(distance(positionOverride.origin)>45.f&&distance(positionOverride.point)>45.f))
                point=positionOverride.origin;
        }
    }
    originalPosition(object,point);
}
void __fastcall Update(void* controller,void*){
    if(thread&&thread!=GetCurrentThreadId()){originalUpdate(controller);return;}
    Flight* flight=nullptr;
    for(auto& value:flights)if(value.controller==reinterpret_cast<std::uintptr_t>(controller)){flight=&value;break;}
    if(!flight){originalUpdate(controller);return;}
    if(!Current(*flight)){*flight={};originalUpdate(controller);return;}
    std::uintptr_t data=0,player=0,root=0,sys=0,engine=0;
    if(!Scene(data,player,root,sys)||data!=flight->data||root!=flight->root||player!=flight->player||
       Resolve(flight->playerRef)!=player){*flight={};originalUpdate(controller);return;}
    unsigned owner=0;
    if(!Read(flight->object+0x58,owner)){*flight={};return;}
    if(owner){
        // A stock interaction-button pickup also reaches here: retire only the
        // exact VR-created controller before it can move a newly held knife.
        bool embedded=false;
        for(auto& receipt:receipts)if(receipt.ref==flight->ref&&receipt.object==flight->object){
            // ProjectileHit can assign the blade to its victim before this
            // update. That is an impact, not a player pickup: keep the exact
            // attachment receipt so a later grip can extract it.
            if(owner!=flight->playerRef&&Identity(receipt))embedded=true;
            else receipt={};
        }
        *flight={};if(!embedded)++caught;
        reinterpret_cast<UpdateFn>(GameAddress::At(executable,0xE10A0))(controller);return;
    }
    unsigned char paused=1;
    float elapsed=0;
    if(!Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||!Read(engine+0xBC,paused)||paused||
       !Read(sys+0x50,elapsed)||!std::isfinite(elapsed)||elapsed<=0||elapsed>.25f)return;
    float origin[3]{};
    reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(flight->object),origin);
    if(!Finite(origin)||std::hypot(origin[0]-flight->point[0],origin[1]-flight->point[1],origin[2]-flight->point[2])>.5f){
        originalPosition(reinterpret_cast<void*>(flight->object),flight->point);
        std::memcpy(origin,flight->point,sizeof(origin));
    }
    Override next{};next.object=flight->object;std::memcpy(next.origin,origin,sizeof(origin));
    for(unsigned a=0;a<3;++a)next.point[a]=origin[a]+flight->velocity[a]*elapsed;
    next.point[1]-=.5f*flight->gravity*elapsed*elapsed;
    flight->velocity[1]-=flight->gravity*elapsed;
    if(!Finite(next.point)){*flight={};return;}
    const auto saved=positionOverride;positionOverride=next;
    originalUpdate(controller);
    positionOverride=saved;++updates;
    DispatchWitnesses(*flight);
    // Native impact can replace and destroy the controller during the call.
    // Revalidate through the reference pool and exact parent before reuse.
    if(!Current(*flight))*flight={};
    else std::memcpy(flight->point,next.point,sizeof(flight->point));
}
}
bool Install(std::uintptr_t base){
    if(installed)return executable==base;
    executable=base;
    std::uintptr_t queryData=0,queryBinding=0;
    if(!Read(GameAddress::At(base,0x2A8DA1),queryData)||queryData!=GameAddress::At(base,0x42083C)||
       !Read(GameAddress::At(base,0x3F3228),queryBinding)||queryBinding!=GameAddress::At(base,0x2A8DA0)||
       !Signature(0x2A8DA0,"a1")||!Signature(0x2A8DA5,"8b88400a0000e9404ef4ff")||
       !Signature(0x1EDBF0,"8b01ff90940300003d040000100f94c0c3")||
       !Signature(0x23EFA0,"81ecbc000000538b9c24c4000000558bac24cc000000")||
       !Signature(0x238650,"578bf98b47048b483cf6c510")||
       !Signature(0x10BBB0,"83ec2453568bf18b46048b483cf6c510")||
       !Signature(0xFD330,"8b41048b503cc1ea0a")||
       !Signature(0x33FC0,"8b54240483ec185556")||
       !Signature(0x12DA50,"8b4424045657508bf133ffe8")||
       !Signature(0x1BED90,"b810cb0000e8869816005355568bf18b4624")||
       !Signature(0xE6910,"8b4904e9f8bbf4ff")||
       !Signature(0x1BEC60,"83ec305355568bf18b462485c057")||
       !Signature(0xE8B60,"56578bf9e8878affff8b4c240c518bc8")||
       !Signature(0xE10A0,"568bf18a46213c0557bf060000007307")||
       !Signature(0x1DC060,"83ec14558be9568d7530")||
       !Signature(0x149B90,"83ec0c568b7424148b4608")||
       !Signature(0x24D190,"568b74240856e8d5e2ffff83c40485c0")||
       !Signature(0x116510,"8b8984000000e98591f5ff")||
       !Signature(0x116520,"8b8984000000e98592f5ff")||
       !Signature(0x116540,"8b4424048b54240c518b898400000050")||
       !Signature(0xE6970,"8b4904e998cbf4ff")||
       !Signature(0x34640,"8a44240484c0740f6a006800002000e8")||
       !Signature(0x6F7B0,"5153c744240400000000a1c0a08b0085")||
       !Signature(0xE5BC0,"a1c0a08b0085c07501cc51")||
       !Signature(0xE6990,"8b4904e9a8cbf4ff")||
       !Signature(0xEA7F0,"e9abc1ffff")||
       !Signature(0xE69C0,"8b4904e9b8dbf4ff")||
       !Signature(0x1113E0,"83ec08538b5c2410568bf18b46583bc3")||
       !Signature(0x114000,"64a1000000006aff683bfe720050")||
       !Signature(0x114C70,"568bf18b464c578b7c240c3bf8")||
       !Signature(0x238E50,"568bf18b06ff901806000084c0")||
       !Signature(0x1F7D70,"83ec18568bf18b0657c7867c0b000000000010")||
       !Signature(0x2052B3,"8b8e840b0000338e7c0b0000750e8b96880b00003396800b00007407")||
       !Signature(0x1EB8E0,"83ec0ca13c088200568bf1")||
       !Signature(0x238F34,"8b877c0b00008945048b8f800b0000894d08")||
       !Signature(0x1F7FDA,"ff90940300003d04000010750a818e800b000000000004")||
       !Signature(0x206690,"8bc1c700f4157900c7400404000010")||
       !Signature(0x1BEE54,"ff9298000000")) {executable=0;return false;}
    NativeHookBatch hooks;
    const auto queue=[&](unsigned rva,void* detour,void** original){
        return hooks.Add(reinterpret_cast<void*>(GameAddress::At(base,rva)),detour,original);
    };
    if(!queue(0x1BED90,reinterpret_cast<void*>(&Update),reinterpret_cast<void**>(&originalUpdate))||
       !queue(0xE6910,reinterpret_cast<void*>(&SetPosition),reinterpret_cast<void**>(&originalPosition))||
       !queue(0x116510,reinterpret_cast<void*>(&AttachImpact),reinterpret_cast<void**>(&originalAttach))||
       !queue(0x238E50,reinterpret_cast<void*>(&Perceive),reinterpret_cast<void**>(&originalPerceive))||
       !queue(0x1F7D70,reinterpret_cast<void*>(&BuildFlags),reinterpret_cast<void**>(&originalFlags))||
       !queue(0x2A8DA0,reinterpret_cast<void*>(&ThrowQuery),reinterpret_cast<void**>(&originalThrowQuery))||
       !queue(0x23EFA0,reinterpret_cast<void*>(&ActorEvent),reinterpret_cast<void**>(&originalActorEvent))||
       !hooks.Enable()){
        executable=0;
        return false;
    }
    const auto module=RuntimePaths::ModuleFile(reinterpret_cast<const void*>(&Install));
    tracePath=module.empty()?std::wstring{}:RuntimePaths::TraceFromFile(module,L"throw-witness.log");
    installed=true;return true;
}
void ConfigureWitnesses(bool enabled){eyewitnessEnabled=enabled;}
bool CaptureAssault(std::uintptr_t player,unsigned playerRef,unsigned victimRef,
                    std::uintptr_t item,const float impact[3],Assault& result){
    result={};if(!installed||!Finite(impact)||!playerRef||!victimRef||playerRef==victimRef)return false;
    if(thread&&thread!=GetCurrentThreadId())return false;
    std::uintptr_t data=0,hero=0,root=0,sys=0,engine=0,model=0;unsigned char paused=1,state=0;float health=0;
    const auto victim=Resolve(victimRef);
    if(!Scene(data,hero,root,sys)||hero!=player||Resolve(playerRef)!=player||!Read(sys+GameLayout::SystemEngineOffset(),engine)||
       !Read(engine+0xBC,paused)||paused||!Slot(victim,0x164,0x23EFA0)||!Slot(victim,0x250,0x116520)||
       !Read(victim+0x5E2,state)||state<1||state>3||!Read(victim+0x928,health)||!std::isfinite(health)||health<=0||
       !Read(victim+0x6C,model)||!model)return false;
    thread=GetCurrentThreadId();Assault receipt;receipt.data=data;receipt.player=player;receipt.root=root;
    receipt.victim=victim;receipt.model=model;receipt.playerRef=playerRef;receipt.victimRef=victimRef;receipt.thread=thread;receipt.tick=GetTickCount();
    reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(player),receipt.position);
    if(!Finite(receipt.position))return false;
    receipt.disguise=Disguise(player);
    Flight flight;flight.player=player;flight.playerRef=playerRef;flight.root=root;flight.object=item;
    float sourcePoint[3]{};if(!SubjectPoint(player,sourcePoint))return false;
    ThrowWitnessLogic::Observer seen[64]{};const auto count=Visible(flight,player,sourcePoint,seen);
    for(unsigned i=0;i<count;++i){flight.witnesses.Add(seen[i]);
        if(seen[i].ref==victimRef&&seen[i].object==victim)receipt.victimSawSource=true;}
    // The cached observer list can lag behind a turn. Confirm current FOV and
    // LOS before retaining the source identity as already seen at impact.
    receipt.victimSawSource=receipt.victimSawSource&&VictimSeesSource(receipt,item);
    receipt.count=ImpactVisible(flight,victim,impact,receipt.observers);
    result=receipt;return true;
}
unsigned DispatchAssault(Assault& receipt){
    if(receipt.consumed)return 0;receipt.consumed=true;
    if(!installed||receipt.thread!=GetCurrentThreadId()||receipt.count>64)return 0;
    if(!AssaultLive(receipt))return 0;
    // A new hit replaces, rather than stacks, this victim's recognition window.
    PendingAssault* pending=nullptr;
    for(auto& p:pendingAssaults)if(p.active&&p.receipt.victimRef==receipt.victimRef){p={};pending=&p;break;}
    if(WitnessActor(receipt.victim)){
        float victimAtImpact[3]{};
        reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(receipt.victim),victimAtImpact);
        if(Finite(victimAtImpact)&&(receipt.victimSawSource||NearbySource(receipt,receipt.position,victimAtImpact))){
            if(!pending)pending=&pendingAssaults[assaultCursor++%16];
            *pending={receipt,0,true};std::memcpy(pending->victimAtImpact,victimAtImpact,sizeof(victimAtImpact));
        }
    }
    unsigned sent=0;
    for(unsigned i=0;i<receipt.count;++i){if(!AssaultLive(receipt))break;
        if(SendAssault(receipt,receipt.observers[i],receipt.position))++sent;
    }
    return sent;
}
unsigned TickAssaults(std::uint32_t now){
    if(!installed||thread!=GetCurrentThreadId())return 0;
    unsigned sent=0;
    for(auto& pending:pendingAssaults){if(!pending.active)continue;const auto& receipt=pending.receipt;
        const auto age=now-receipt.tick;
        if((pending.identified?now-pending.identifiedTick>2000:age>2500)||!AssaultLive(receipt)||!WitnessActor(receipt.victim)){
            if(pending.identified)++identityUnconfirmed;pending={};continue;
        }
        // Let the hit reaction start before replacing the victim's AI action.
        if(age<200||(pending.checked&&now-pending.checked<80))continue;
        pending.checked=now;
        float source[3]{};std::memcpy(source,pending.identified?pending.lastSeen:receipt.position,sizeof(source));
        if(!receipt.victimSawSource&&!pending.identified){
            reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(receipt.player),source);
            if(!NearbySource(receipt,source,pending.victimAtImpact)||Disguise(receipt.player)!=receipt.disguise){pending={};continue;}
            if(!VictimSeesSource(receipt))continue;
            pending.identified=true;pending.identifiedTick=now;std::memcpy(pending.lastSeen,source,sizeof(source));
        }
        if(pending.lastSent){
            const auto ack=ReadIdentity(receipt);
            if(ack!=IdentityAck::Waiting){
                if(ack==IdentityAck::Accepted)++identityAccepted;else ++identityUnavailable;
                pending={};continue;
            }
            if(now-pending.lastSent<250)continue;
        }
        if(!SendAssault(receipt,{receipt.victimRef,receipt.victim},source)){pending={};continue;}
        ++sent;identityLastVictim=receipt.victimRef;
        if(pending.lastSent)++identityRetries;pending.lastSent=now;
        Trace("physical-assault-recognized victim=%u afterMs=%u seenAtImpact=%u",receipt.victimRef,age,receipt.victimSawSource?1u:0u);
        if(receipt.victimSawSource){pending={};continue;}
        // A hit-state handler ignores equal-priority91F events. A delivered
        // message is not proof that its known identity reached Human+50.
        // Retain the already SEEN source and retry ordinary priority4 only
        // while that filter rejects it, stopping on a read-only acceptance.
        const auto ack=ReadIdentity(receipt);
        if(ack==IdentityAck::Waiting)continue;
        if(ack==IdentityAck::Accepted)++identityAccepted;else ++identityUnavailable;
        pending={};
    }
    return sent;
}
bool Eligible(std::uintptr_t item){
    if(!installed||!Slot(item,0x108,0xE8B60)||!Slot(item,0x98,0xE6910)||!Slot(item,0x274,0x10F060))return false;
    const auto templ=reinterpret_cast<std::uintptr_t>(reinterpret_cast<TemplateFn>(GameAddress::At(executable,0x10F060))(reinterpret_cast<void*>(item)));
    if(!templ||!Slot(templ,0x2B4,0x24A900))return false;
    const int category=reinterpret_cast<TypeFn>(GameAddress::At(executable,0x24A900))(reinterpret_cast<void*>(templ));
    const int type=reinterpret_cast<ItemTypeFn>(GameAddress::At(executable,0x24D190))(reinterpret_cast<void*>(item));
    return ItemPolicy::NativeImpactThrow(category,type);
}
bool Recoverable(std::uint32_t ref,std::uintptr_t item){return Recovery(ref,item)!=nullptr;}
bool ReadRecoveryPose(std::uint32_t ref,std::uintptr_t item,float basis[9],float position[3]){
    auto* receipt=Recovery(ref,item);if(!receipt||!basis||!position)return false;
    std::uintptr_t geometry=0;unsigned flags=0;
    if(!Read(item+4,geometry)||!geometry||!Read(geometry+0x3C,flags))return false;
    using PoseFn=void(__thiscall*)(void*,float*,float*);
    if(flags&0x200000){
        if(!Attachment(*receipt)&&!FindAttachment(*receipt))return false;
        std::uintptr_t model=0,lookup=0,bones=0;unsigned count=0;unsigned char ids[4]{};
        if(!Read(receipt->actor+0x6C,model)||!model||!Read(model+0xC,lookup)||!lookup||!Read(lookup,ids)||
           !Read(model+0x294,bones)||!bones||!Read(model+0x1FC,count)||!count||count>256||
           !Slot(receipt->actor,0x260,0x116540))return false;
        // Follow the recorded victim attachment directly. GetItemRootTM
        // resolves item ownership again; death may already have cleared it.
        using AttachedFn=void(__thiscall*)(void*,void*,float*,float*);
        reinterpret_cast<AttachedFn>(GameAddress::At(executable,0x116540))(reinterpret_cast<void*>(receipt->actor),reinterpret_cast<void*>(geometry),basis,position);
        reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE6970))(reinterpret_cast<void*>(receipt->actor),basis,position);
    }else{
        reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE6990))(reinterpret_cast<void*>(item),basis,position);
    }
    return Live(*receipt)&&Finite(basis)&&Finite(basis+3)&&Finite(basis+6)&&Finite(position);
}
std::size_t RecoveryRefs(std::uint32_t* refs,std::size_t capacity){
    if(!refs||!installed||thread!=GetCurrentThreadId())return 0;
    std::size_t count=0;
    for(auto& value:receipts){
        if(value.object&&!Identity(value))value={};
        if(value.object&&!Live(value)){unsigned flags=0;std::uintptr_t geometry=0;
            if(Read(value.object+4,geometry)&&Read(geometry+0x3C,flags)&&(flags&0x200000))FindAttachment(value);}
        if(value.object&&Live(value)&&count<capacity)refs[count++]=value.ref;
    }
    return count;
}
void ResetRecovery(){for(auto& value:receipts)value={};for(auto& value:releaseWatch)value={};for(auto& value:pendingAssaults)value={};receiptCursor=0;assaultCursor=0;throwNotice={};}
void PrepareRelease(std::uintptr_t item,std::uint32_t ref,std::uintptr_t player,std::uint32_t playerRef){
    if(!installed||(thread&&thread!=GetCurrentThreadId())||Resolve(ref)!=item||Resolve(playerRef)!=player||!Eligible(item)||!Slot(item,0x100,0xE6FC0))return;
    unsigned owner=0;std::uintptr_t data=0,livePlayer=0,root=0,sys=0;
    if(!Read(item+0x58,owner)||owner!=playerRef||!Scene(data,livePlayer,root,sys)||livePlayer!=player)return;
    thread=GetCurrentThreadId();for(auto& prior:releaseWatch)if(prior.item==item)prior={};
    auto& saved=releaseWatch[watchCursor++%2];saved={};lastWatcherCount=0;
    const auto watch=reinterpret_cast<std::uintptr_t>(reinterpret_cast<CreateFn>(GameAddress::At(executable,0xE6FC0))(reinterpret_cast<void*>(item),"ItemWatch"));
    std::uintptr_t parent=0,block=0,tail=0;int per=0,words=0,total=0,blockWords=0;
    if(!watch||!Read(watch+0x24,parent)||parent!=item||!Read(watch+0x34,block)||!Read(watch+0x38,tail)||
       !Read(watch+0x3C,per)||!Read(watch+0x40,blockWords)||!Read(watch+0x44,total)||!Read(watch+0x48,words)||
       per<1||per>4096||words<1||words>16||blockWords!=per*words||total<1||total>64)return;
    ReleaseWatch next{};next.item=item;next.ref=ref;next.player=player;next.playerRef=playerRef;next.data=data;next.root=root;next.tick=GetTickCount();
    std::uintptr_t visited[64]{};unsigned visits=0;int remaining=total;
    while(block&&remaining>0){
        if(visits==64)return;for(unsigned i=0;i<visits;++i)if(visited[i]==block)return;visited[visits++]=block;
        int used=0;std::uintptr_t following=0;
        if(!Read(block+4,following)||!Read(block+8,used)||used<1||used>blockWords||used%words||used/words>remaining)return;
        for(int i=0;i<used/words;++i){unsigned actorRef=0;std::uintptr_t object=0,table=0;
            if(!Read(block+0x10+i*words*4,actorRef))return;
            if(!(object=Resolve(actorRef))||!Read(object,table)||!table)continue;
            bool duplicate=false;for(unsigned j=0;j<next.count;++j)duplicate=duplicate||next.watchers[j].ref==actorRef;
            if(!duplicate)next.watchers[next.count++]={actorRef,object,table};
        }
        remaining-=used/words;if(!remaining){if(following||block!=tail)return;break;}block=following;
    }
    if(remaining)return;saved=next;lastWatcherCount=next.count;if(next.count)++witnessSnapshots;
}
bool PreparePickup(std::uint32_t ref,std::uintptr_t item){
    lastRecoveryFailure=1;auto* receipt=Recovery(ref,item);if(!receipt)return false;
    std::uintptr_t geometry=0;unsigned flags=0;
    lastRecoveryFailure=2;if(!Read(item+4,geometry)||!geometry||!Read(geometry+0x3C,flags))return false;
    lastRecoveryFailure=3;if((flags&0x200000)&&!Attachment(*receipt)&&!FindAttachment(*receipt))return false;
    for(auto& flight:flights)if(flight.ref==ref&&flight.object==item){
        if(Current(flight)){const auto controller=flight.controller;flight={};
            reinterpret_cast<UpdateFn>(GameAddress::At(executable,0xE10A0))(reinterpret_cast<void*>(controller));++caught;
        }else flight={};
    }
    if(flags&0x200000){
        // Native model removes this exact locator/bone from its attachment
        // array; merely changing ownership leaves it animated on the corpse.
        using DetachFn=void(__thiscall*)(void*,void*,unsigned);
        reinterpret_cast<DetachFn>(GameAddress::At(executable,0x116520))(reinterpret_cast<void*>(receipt->actor),reinterpret_cast<void*>(geometry),receipt->bone);
        if(!Identity(*receipt))return false;
        unsigned owner=0;
        if(!Read(item+0x58,owner))return false;
        if(owner){
            if(owner!=receipt->actorRef||!Slot(item,0x27C,0x1113E0))return false;
            using OwnerFn=void(__thiscall*)(void*,unsigned,void*,bool,bool);
            reinterpret_cast<OwnerFn>(GameAddress::At(executable,0x1113E0))(reinterpret_cast<void*>(item),0,
                reinterpret_cast<void*>(receipt->root),false,false);
        }
        using BoolFn=void(__thiscall*)(void*,bool);
        reinterpret_cast<BoolFn>(GameAddress::At(executable,0x34640))(reinterpret_cast<void*>(geometry),false);
        // Vtable+A8 is Hide(bool), not Display(bool). 434580 sets bit800
        // when true: the previous call made the successfully recovered item
        // invisible as soon as it left the corpse.
        reinterpret_cast<BoolFn>(GameAddress::At(executable,0xE69C0))(reinterpret_cast<void*>(item),false);
        if(!Read(geometry+0x3C,flags)||(flags&0x200000))return false;
        unsigned state=0;if(!Read(item+0x4C,state))return false;
        if(state!=1){
            std::uintptr_t table=0,entry=0;
            if(!Read(item,table)||!Read(table+0x25C,entry)||
               (entry!=GameAddress::At(executable,0x114000)&&entry!=GameAddress::At(executable,0x114C70)))return false;
            using StateFn=bool(__thiscall*)(void*,int,void*);
            if(!reinterpret_cast<StateFn>(entry)(reinterpret_cast<void*>(item),1,nullptr))return false;
        }
        receipt->actor=receipt->model=0;receipt->actorRef=0;
    }
    const bool result=Live(*receipt);lastRecoveryFailure=result?0:4;return result;
}
bool InFlight(std::uint32_t ref,std::uintptr_t item){
    if(!installed||thread!=GetCurrentThreadId())return false;
    for(const auto& flight:flights)if(flight.ref==ref&&flight.object==item&&Current(flight))return true;
    return false;
}
bool Begin(std::uintptr_t item,std::uint32_t ref,std::uintptr_t player,std::uint32_t playerRef,const float velocity[3],float gravity,const float* releasePosition){
    if(thread&&thread!=GetCurrentThreadId())return false;
    if(!Eligible(item)||!Finite(velocity)||!std::isfinite(gravity)||gravity<=0||gravity>10000||Resolve(ref)!=item||Resolve(playerRef)!=player)return false;
    std::uintptr_t data=0,current=0,root=0,sys=0;unsigned owner=1;
    if(!Scene(data,current,root,sys)||current!=player||!Read(item+0x58,owner)||owner)return false;
    const float speed=std::hypot(std::hypot(velocity[0],velocity[1]),velocity[2]);
    if(speed<1||speed>10000){++rejected;return false;}
    Flight* free=nullptr;
    for(auto& flight:flights){
        // Native ChangeController can recycle the same component address.
        // A rethrow must never leave two velocity records for one item.
        if(flight.object&&(flight.object==item||!Current(flight)))flight={};
        if(!flight.object&&!free)free=&flight;
    }
    if(!free){++rejected;return false;}
    float origin[3]{};
    if(releasePosition)std::memcpy(origin,releasePosition,sizeof(origin));
    else reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(item),origin);
    if(!Finite(origin)){++rejected;return false;}
    thread=GetCurrentThreadId();
    originalPosition(reinterpret_cast<void*>(item),origin);
    const auto controller=reinterpret_cast<std::uintptr_t>(reinterpret_cast<CreateFn>(GameAddress::At(executable,0xE8B60))(reinterpret_cast<void*>(item),"ZGEOM_KnifeThrower"));
    Flight candidate{item,controller,player,data,root,ref,playerRef,{},gravity};
    if(!Current(candidate)){++rejected;return false;}
    originalPosition(reinterpret_cast<void*>(item),origin);
    float point[3]{};
    for(unsigned a=0;a<3;++a)point[a]=origin[a]+velocity[a]/speed*1500.f;
    reinterpret_cast<SetPosFn>(GameAddress::At(executable,0x1BEC60))(reinterpret_cast<void*>(controller),point);
    originalPosition(reinterpret_cast<void*>(item),origin);
    std::memcpy(candidate.point,origin,sizeof(origin));
    // Native initialization owns orientation and flight state; source REF is
    // assigned at this same point by 60F19B so hits belong to the releasing actor.
    std::memcpy(reinterpret_cast<void*>(controller+0x3C),&playerRef,4);
    if(ItemPolicy::Hammer(reinterpret_cast<ItemTypeFn>(GameAddress::At(executable,0x24D190))(reinterpret_cast<void*>(item)))){
        // 60F1AC..60F222 swaps up/right, negates the new up and spins around
        // axis3 for both hammer variants. Keep their authored geometry axis.
        using RootFn=void(__thiscall*)(void*,float*,float*);
        using SetRootFn=void(__thiscall*)(void*,const float*,const float*);
        float basis[9]{},origin[3]{};
        reinterpret_cast<RootFn>(GameAddress::At(executable,0xE6990))(reinterpret_cast<void*>(item),basis,origin);
        for(unsigned a=0;a<3;++a){float old=basis[3+a];basis[3+a]=-basis[6+a];basis[6+a]=old;}
        reinterpret_cast<SetRootFn>(GameAddress::At(executable,0xEA7F0))(reinterpret_cast<void*>(item),basis,origin);
        const unsigned char axis=3;std::memcpy(reinterpret_cast<void*>(controller+0x60),&axis,1);
    }
    std::memcpy(candidate.velocity,velocity,sizeof(candidate.velocity));*free=candidate;++started;
    for(auto& value:receipts)if(value.object==item||!Live(value))value={};
    auto& receipt=receipts[receiptCursor++%64];receipt={item,data,player,root,0,0,ref,playerRef};
    Read(item+0x50,receipt.templateRef);
    if(eyewitnessEnabled&&WitnessScene(*free)){
        auto& ticket=free->witnesses;ticket.scene=root;ticket.source=playerRef;ticket.item=ref;ticket.tick=GetTickCount();
        float release[3]{};const bool subjectReady=SubjectPoint(player,release);
        reinterpret_cast<PoseFn>(GameAddress::At(executable,0xE68E0))(reinterpret_cast<void*>(player),free->releasePosition);
        std::uintptr_t outfit=0,table=0;
        if(Read(player+0xFD0,outfit)&&Read(outfit,table)&&table){
            const auto outfitRef=reinterpret_cast<unsigned(__thiscall*)(void*)>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(outfit));
            if(Resolve(outfitRef)==outfit)free->releaseDisguise=outfitRef;
        }
        ThrowWitnessLogic::Observer seen[64]{};
        const auto count=subjectReady&&Finite(free->releasePosition)?Visible(*free,player,release,seen):0;
        for(unsigned i=0;i<count;++i)ticket.Add(seen[i]);
        ++eyewitnessReleases;eyewitnessCaptured+=static_cast<unsigned long>(ticket.count);
        Trace("eyewitness-release item=%u source=%u seen=%u",ref,playerRef,static_cast<unsigned>(ticket.count));
    }
    throwNotice={receipt,GetTickCount()};
    Trace("release item=%u player=%u",ref,playerRef);
    NotifyThrow(candidate);return true;
}
Stats Snapshot(){return {started.load(),rejected.load(),updates.load(),caught.load(),attachments.load(),deferredAttachments.load(),
    recoveredAttachments.load(),witnessSnapshots.load(),witnessSignals.load(),lastRecoveryFailure.load(),lastWatcherCount.load(),
    perceptionWindows.load(),perceptionObserved.load(),lastPerceptionEvent.load(),flagBuilds.load(),flagWindows.load(),perceptionCalls.load(),
    throwQueryCalls.load(),throwQueryNative.load(),throwQueryPhysical.load(),
    eyewitnessReleases.load(),eyewitnessCaptured.load(),eyewitnessHits.load(),eyewitnessConfirmed.load(),eyewitnessSignals.load(),eyewitnessOccluded.load(),eyewitnessLastRef.load(),
    identityAccepted.load(),identityRetries.load(),identityUnconfirmed.load(),identityUnavailable.load(),identityLastVictim.load()};}
}
