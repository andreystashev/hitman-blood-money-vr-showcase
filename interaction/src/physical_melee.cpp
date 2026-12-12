#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include "../../src/native_animation_sample.hpp"
#include "../../src/camera_anchor.hpp"
#include <windows.h>
#include "physical_melee.hpp"
#include "../../src/native_hostage_action.hpp"
#include "physical_melee_settings.hpp"
#include "physical_melee_logic.hpp"
#include "melee_stun_logic.hpp"
#include "melee_audio.hpp"
#include "melee_debug_inventory.hpp"
#include "item_policy.hpp"
#include "immersive_tool_logic.hpp"
#include "../../src/hand_palm.hpp"
#include "../../src/mod_features.hpp"
#include "native_tool_sound.hpp"
#include "native_knife_throw.hpp"
#include "MinHook.h"
#include "../../hands/src/hands_math.hpp"
#include <atomic>
#include <cwchar>
#include <vector>

static_assert(sizeof(void*)==4,"Physical melee native adapter is x86 only");
namespace PhysicalMelee { namespace {
namespace L=PhysicalMeleeLogic;
std::uintptr_t executable=0;
std::atomic<bool> installed{false},enabled{false};
bool stunEnabled=true,punchEnabled=false,gunButtEnabled=false,disarmEnabled=false,punchKnockout=true;
bool thrownHitsEnabled=false;
float punchKnockoutSpeed=4.2f;
bool nativeStunAudioKnown=false;
ImmersiveToolLogic::Trigger stunTrigger[2];
struct StunContact {unsigned ref=0;DWORD tick=0;} stunContacts[2];
struct StunVoice {
    std::uintptr_t player=0,root=0;std::uint64_t scene=0;unsigned ref=0;
    DWORD tick=0,attempt=0;bool checked=false;
    std::uintptr_t sound=0,bank=0;unsigned size=0,index=0,voice=0;
} stunVoice[2];
float scale=100;
L::Engine logic;
MeleeStunLogic::Accumulation stunAccumulation;
MeleeStunLogic::ActiveClock stunClock;
Stats stats{};SRWLOCK statsLock=SRWLOCK_INIT;
std::atomic<DWORD> thread{0};
bool compactReactions=true;
using ReactionFn=const char*(__thiscall*)(void*,const unsigned short*,bool,unsigned*);
ReactionFn originalReaction=nullptr;
struct ReactionScope {std::uintptr_t actor=0;Stats* out=nullptr;} reactionScope;
const char* __attribute__((thiscall)) CompactReaction(void* actor,const unsigned short* part,bool alternate,unsigned* flags){
    if(compactReactions&&thread==GetCurrentThreadId()&&reactionScope.actor==reinterpret_cast<std::uintptr_t>(actor)&&part&&flags){
        // Preserve the real hit region in HITINFO. Only select the short native
        // torso flinch instead of a full-body /Hit/*Big pose for a minor VR hit.
        *flags=1;if(reactionScope.out)++reactionScope.out->compactReactions;
        return reinterpret_cast<const char*>(GameAddress::At(executable,((*part&0xFF00)?0x38F1B4:0x38F1A4)));
    }
    return originalReaction?originalReaction(actor,part,alternate,flags):nullptr;
}
struct RenderCache {
    std::uintptr_t player=0;std::uint32_t tick=0,calibration=0,refs[2]{};
    HandsMath::Transform poses[2]{},wrists[2]{};bool valid[2]{};unsigned long samples=0;
} rendered;
SRWLOCK renderLock=SRWLOCK_INIT;
struct Coli {
    float origin[3]{},delta[3]{},point[3]{},fraction=1;
    unsigned metadata[5]{},ref=0;float triangle[9]{};unsigned char enabled=1,padding[3]{};
};
static_assert(sizeof(Coli)==0x68&&offsetof(Coli,ref)==0x3C,"Native COLI ABI");
struct Packet {std::uint32_t coli=0,unknown=0,weapon=0,attacker=0,other[2]{};Coli inlineColi{};
    unsigned kind=0;unsigned char flag=0,pad[3]{};float damage=0;unsigned tail=0;};
static_assert(sizeof(Packet)==0x90&&offsetof(Packet,inlineColi)==0x18&&offsetof(Packet,damage)==0x88,"Native HITINFO ABI");
struct Api {
    using Resolve=void*(__cdecl*)(unsigned);
    using Ref=unsigned(__thiscall*)(void*);
    using Collision=bool(__thiscall*)(void*,Coli*,int,int,int,bool,bool);
    using Part=unsigned short*(__thiscall*)(void*,unsigned short*,const float*,const float*);
    using Ctor=void*(__thiscall*)(void*,int,unsigned);
    using Damage=void(__thiscall*)(void*,void*);
    using Flags=void(__thiscall*)(void*,unsigned,unsigned);
    using Wake=bool(__thiscall*)(void*,bool,bool,bool);
    using Impulse=void(__thiscall*)(void*,const float*,float,const float*);
    using Effect=void(__thiscall*)(void*,const float*,const float*,int);
    using Message=void(__thiscall*)(void*,unsigned,void*,unsigned);
    using Animation=void*(__thiscall*)(void*,const char*);
    using VoiceSlot=unsigned(__thiscall*)(void*,unsigned);
    using Speaking=bool(__thiscall*)(void*);
    using Speech=unsigned(__thiscall*)(void*,unsigned,int);
    using ItemType=int(__cdecl*)(void*);
    Resolve resolve=nullptr;Ref ref=nullptr;Collision collision=nullptr;Part part=nullptr;
    Ctor ctor=nullptr;Damage damage=nullptr;Flags flags=nullptr;
    Wake wake=nullptr;Impulse impulse=nullptr;Effect effect=nullptr;Message message=nullptr;
    Animation animation=nullptr;
    VoiceSlot voiceSlot=nullptr;Speaking speaking=nullptr;Speech speech=nullptr;
    ItemType itemType=nullptr;
} api;
std::uintptr_t facePainCue=0;
NativeAnimationSample::Init initFaceSample=nullptr;
NativeAnimationSample::Decode decodeFaceSample=nullptr;
NativeAnimationSample::Fit fitFaceSample=nullptr;
constexpr unsigned FaceIntervalMs=240,FaceKeys=7;
struct FaceReaction {
    MeleeStunLogic::Actor actor{};
    DWORD started=0;
    std::uint32_t frame=0;
    DWORD elapsed=0;
    CaptiveAnimation::Pose keys[FaceKeys]{};
} faceReactions[4];
template<class T> bool Read(std::uintptr_t at,T& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
    reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);}
bool Prefix(unsigned rva,const char* hex){for(unsigned i=0;hex[i*2];++i){const auto d=[](char c){return c<='9'?c-'0':c-'a'+10;};
    unsigned char b=0;if(!Read(GameAddress::At(executable,rva)+i,b)||unsigned(b)!=GameSignature::Byte(rva+i,(d(hex[2*i])<<4)|d(hex[2*i+1])))return false;}return true;}
bool Slot(std::uintptr_t object,unsigned offset,unsigned rva){std::uintptr_t table=0,fn=0;
    return Read(object,table)&&table&&Read(table+offset,fn)&&fn==GameAddress::At(executable,rva);}
std::uintptr_t Resolve(unsigned ref){return ref&&api.resolve?reinterpret_cast<std::uintptr_t>(api.resolve(ref)):0;}
L::V Vector(const float p[3]){return {p[0],p[1],p[2]};}
void Store(L::V p,float out[3]){out[0]=p.x;out[1]=p.y;out[2]=p.z;}
L::V World(const InteractionGame::Transform& pose,L::V local){
    return Vector(pose.position)+L::V{local.x*pose.basis[6]+local.y*pose.basis[3]+local.z*pose.basis[0],
        local.x*pose.basis[7]+local.y*pose.basis[4]+local.z*pose.basis[1],local.x*pose.basis[8]+local.y*pose.basis[5]+local.z*pose.basis[2]}*scale;
}
bool Scene(std::uintptr_t player,std::uintptr_t& root){std::uintptr_t data=0,live=0,sys=0,engine=0;unsigned char paused=1;
    return Read(GameAddress::At(executable,0x42083C),data)&&data&&Read(data+0xA40,live)&&live==player&&
        Read(GameAddress::At(executable,0x420820),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&
        Read(engine+0xBC,paused)&&!paused&&Read(engine+0x90,root)&&root&&Slot(root,0x264,0xFD330);
}
bool Actor(std::uintptr_t actor,std::uintptr_t player,float& health){unsigned char state=0;std::uintptr_t model=0,bones=0,modifier=0;unsigned count=0;
    return actor&&actor!=player&&Slot(actor,0x250,0x116520)&&Slot(actor,0x328,0x10CE30)&&
        Read(actor+0x5E2,state)&&state<=3&&Read(actor+0x928,health)&&std::isfinite(health)&&std::fabs(health)<1e6f&&(state==0||health>0)&&
        Read(actor+0x84,modifier)&&modifier&&Read(actor+0x6C,model)&&model&&Read(model+0x1FC,count)&&count>1&&count<=512&&
        Read(model+0x294,bones)&&bones;
}
bool StartFaceReaction(std::uintptr_t actor,unsigned ref,void* animation){
    if(!initFaceSample||!decodeFaceSample||!fitFaceSample||!animation)return false;
    const auto clip=reinterpret_cast<std::uintptr_t>(animation);
    std::uintptr_t model=0,lookup=0,pool=0,first=0,sys=0,engine=0,resource=0,raw=0;
    unsigned entries=0,loaded=0;
    short frames=0;
    if(!Read(actor+0x6C,model)||!model||!Read(model+0xC,lookup)||!lookup||
       !Read(GameAddress::At(executable,0x5AC998),pool)||!Read(pool,first)||!first||
       !Read(pool+4,entries)||entries>65536||clip<first||(clip-first)%64||(clip-first)/64>=entries||
       !Read(clip+4,frames)||frames<2||frames>10000||!Read(clip+8,loaded)||!(loaded&4u)||
       !Read(GameAddress::At(executable,0x420820),sys)||!sys||
       !Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||
       !Read(engine+0x18,resource)||!resource||!Read(resource+0x10,raw)||!raw)return false;

    constexpr unsigned armBones[]{15,16,17,21,22,23};
    unsigned char armIndices[std::size(armBones)]{};
    for(unsigned i=0;i<std::size(armBones);++i)
        if(!Read(lookup+armBones[i],armIndices[i])||armIndices[i]<2)return false;
    const auto now=GetTickCount();
    auto* reaction=&faceReactions[0];
    for(auto& entry:faceReactions){
        if(entry.actor.model==model){reaction=&entry;break;}
        if(!entry.actor.ref||(reaction->actor.ref&&now-entry.started>now-reaction->started))reaction=&entry;
    }
    reaction->actor={};
    // Pacify_Ambient_01 protects the face near frame 12. Sample its rise
    // and recovery at 25 frames/sec. The NPC keeps its native leg animation.
    for(unsigned key=0;key<FaceKeys;++key){
        const float frame=std::min(float(key*6),float(frames-1)-.001f);
        auto& pose=reaction->keys[key];
        if(!NativeAnimationSample::Pose(model,clip,frame,resource,initFaceSample,decodeFaceSample,fitFaceSample,
            [](std::uintptr_t at,auto& value){return Read(at,value);},pose,true))return false;
        for(auto index:armIndices){
            if(index>=pose.count)return false;
            float magnitude=0;
            for(float q:pose.q[index])magnitude+=q*q;
            if(magnitude<.5f)return false;
        }
    }
    reaction->started=now;
    reaction->elapsed=0;
    reaction->frame=0;
    reaction->actor={ref,actor,model};
    return true;
}
struct Exclude {
    std::uintptr_t geometry[4]{};unsigned masks[4]{},n=0;
    explicit Exclude(const InteractionGame::Context& context,std::uintptr_t extra=0){const std::uintptr_t objects[]{context.player,context.hand[0].object,context.hand[1].object,extra};
        for(const auto object:objects){std::uintptr_t geom=0;unsigned flags=0;if(!object||!Read(object+4,geom)||!geom||!Read(geom+0x3C,flags)||!(flags&0x16u))continue;
            bool duplicate=false;for(unsigned i=0;i<n;++i)duplicate=duplicate||geometry[i]==geom;if(duplicate)continue;
            geometry[n]=geom;masks[n++]=flags&0x16u;api.flags(reinterpret_cast<void*>(geom),0,flags&0x16u);}}
    ~Exclude(){while(n){--n;api.flags(reinterpret_cast<void*>(geometry[n]),masks[n],0);}}
};
struct Native final:L::Adapter {
    const InteractionGame::Context* context=nullptr;std::uintptr_t root=0,excludedObject=0;
    double mapping[9]{};Coli contacts[(L::MaxPoints+4)*2]{};unsigned used=0;Stats* out=nullptr;
    bool Live(){std::uintptr_t current=0;return context&&Resolve(context->playerRef)==context->player&&Scene(context->player,current)&&current==root;}
    bool IsHeldCaptive(std::uintptr_t actor)const{
        return actor&&NativeHostageAction::HeldActor(executable,context->player,[](std::uintptr_t at,auto& value){return Read(at,value);})==actor;
    }
    bool Owned(unsigned hand,unsigned ref){if(!context||hand>=2)return false;
        unsigned slot=0,owner=0;const auto& item=context->hand[hand];
        if(ref==L::FistRef(hand))return !item.ref&&Read(context->player+(hand?0x3A8:0x328),slot)&&!slot;
        return ref&&item.valid&&item.ref==ref&&Resolve(ref)==item.object&&
            Read(context->player+(hand?0x3A8:0x328),slot)&&slot==ref&&Read(item.object+0x58,owner)&&owner==context->playerRef;
    }
    MeleeStunLogic::Scene StunScene()const{return {context->player,root,context->sceneGeneration?context->sceneGeneration:context->generation};}
    unsigned StunState(MeleeStunLogic::Actor actor){
        std::uintptr_t model=0;unsigned char state=0;float health=0;
        return Resolve(actor.ref)==actor.object&&Read(actor.object+0x6C,model)&&model==actor.model&&Read(actor.object+0x5E2,state)&&
            Read(actor.object+0x928,health)&&std::isfinite(health)&&(state==0||health>0)?state:4u;
    }
    void ObserveStun(DWORD now=stunClock.Now()){
        if(!Live())return;
        stunAccumulation.Observe(StunScene(),[&](MeleeStunLogic::Actor actor){return StunState(actor);});
        stunAccumulation.CompleteOverdue(now,[&](MeleeStunLogic::Actor actor){
            if(!Live()||StunState(actor)!=1||!Slot(actor.object,0x5FC,0x103210))return false;
            using Knockout=void(__thiscall*)(void*);
            reinterpret_cast<Knockout>(GameAddress::At(executable,0x103210))(reinterpret_cast<void*>(actor.object));
            if(out)++out->stunKnockoutFallbacks;
            return StunState(actor)==2||StunState(actor)==3;
        });
        if(out)out->stunPending=stunAccumulation.Pending();
    }
    void FaceVoice(std::uintptr_t actor,unsigned ref){
        if(!facePainCue||!api.speech||!Live()||Resolve(ref)!=actor||!Slot(actor,0x660,0x237440))return;
        unsigned cue=0,bank=0;unsigned char state=0;
        std::uintptr_t system=0,audio=0;
        if(!Read(actor+0x5E2,state)||state!=1||!Read(actor+0x20C,bank)||!bank||
           !Read(facePainCue,cue)||!cue||cue>=0x7F||
           !Read(GameAddress::At(executable,0x420820),system)||!system||!Read(system+0xB0C,audio)||!audio)return;
        auto* target=reinterpret_cast<void*>(actor);
        if(api.speaking(target))return;
        const auto line=api.voiceSlot(reinterpret_cast<void*>(actor+0x20C),cue);
        if(line)api.speech(target,line,0);
    }
    void Flinch(std::uintptr_t actor,const Coli& contact,bool faceCover=false){
        unsigned char state=0;
        if(!api.animation||!Live()||Resolve(contact.ref)!=actor||!Read(actor+0x5E2,state)||state!=1||
           !Slot(actor,0x1F4,0x102A80))return;
        auto* target=reinterpret_cast<void*>(actor);
        void* animation=nullptr;
        if(faceCover){
            animation=api.animation(target,"/CloseCombat/Pacify_Ambient_01");
            if(StartFaceReaction(actor,contact.ref,animation)){
                if(out)++out->flinchStarts;
                FaceVoice(actor,contact.ref);
                return;
            }
            if(!animation)animation=api.animation(target,"/CloseCombat/Pacify_Front_01");
        }
        if(!animation){
            unsigned short part=0;
            api.part(target,&part,contact.point,contact.delta);
            const auto name=reinterpret_cast<const char*>(GameAddress::At(executable,(part&0xFF00)?0x38F1B4:0x38F1A4));
            animation=api.animation(target,name);
        }
        // Stock Alllevels_Human also uses this upper-body hit link. Some actor
        // variation maps lack the generic directional link selected above.
        if(!animation)animation=api.animation(target,"/Hit/UB_Hit_Torso");
        if(!animation){if(out)++out->flinchFailures;return;}
        if(!Live()||Resolve(contact.ref)!=actor||!Read(actor+0x5E2,state)||state!=1)return;
        using Play=std::uintptr_t(__thiscall*)(void*,void*,unsigned,float,float,float);
        const unsigned flags=faceCover?0x8001u:1u;
        // The end argument is in clip frames. -1 uses the native endpoint.
        const auto channel=reinterpret_cast<Play>(GameAddress::At(executable,0x102A80))(target,animation,flags,0.f,-1.f,1.f);
        if(out){if(channel)++out->flinchStarts;else ++out->flinchFailures;}
        if(channel&&faceCover)FaceVoice(actor,contact.ref);
    }
    bool Trace(L::V from,L::V to,Coli& hit){
        if(!Live()||!L::Finite(from)||!L::Finite(to))return false;
        hit={};Store(from*scale,hit.origin);Store((to-from)*scale,hit.delta);
        Exclude exclusion(*context,excludedObject);++out->casts;
        // Native thrown blades query 0x16: actors, bodies and physical world.
        return api.collision(reinterpret_cast<void*>(root),&hit,0,0x16,-1,true,true)&&
            std::isfinite(hit.fraction)&&hit.fraction>=0&&hit.fraction<=1&&L::Finite(Vector(hit.point));
    }
    L::Contact Cast(unsigned hand,L::V from,L::V to)override{
        L::Contact result{};if(!context||hand>=2||used>=std::size(contacts)||!Owned(hand,context->hand[hand].ref?context->hand[hand].ref:L::FistRef(hand)))return result;
        Coli hit{};if(!Trace(from,to,hit))return result;
        const auto actor=Resolve(hit.ref);float health=0;
        // Passing the free wrist alongside its captive is not a melee strike.
        // Native firearm rays and the NPC's hit geometry remain independent.
        if(IsHeldCaptive(actor))return result;
        const unsigned ticket=used++;contacts[ticket]=hit;result.hit=true;result.fraction=hit.fraction;result.ticket=ticket;result.point=Vector(hit.point)*(1/scale);
        out->lastContactRef=hit.ref;std::uintptr_t table=0;Read(actor,table);out->lastContactTable=table;
        if(Actor(actor,context->player,health)){
            float direction[3]{};const L::V movement=to-from;const float len=L::Length(movement);if(len<.00001f)return result;
            Store(movement*(1/len),direction);unsigned short part=0;
            // 63D3C1 pushes direction, then point, then output: thiscall
            // arguments are (out, point, direction), not (out, direction, point).
            api.part(reinterpret_cast<void*>(actor),&part,hit.point,direction);
            result.region=L::BodyPart(part);result.actor=hit.ref;
            if(result.region==L::Region::Unknown&&L::Weapon(context->hand[hand].type)==L::Family::GunButt)
                result.region=L::Region::Torso;
        }
        return result;
    }
    bool ClearPath(L::V from,L::V target,unsigned actor){
        const auto delta=target-from;const float length=L::Length(delta);if(length<.005f)return true;
        Coli hit{};
        if(!Trace(from,target+delta*(.005f/length),hit))return Live();
        return hit.ref==actor||hit.fraction>=std::max(0.f,1.f-.02f/length);
    }
    bool Stun(unsigned hand,const L::Contact& contact){
        if(!Live()||hand>1||contact.ticket>=used||!contact.actor||
           context->hand[hand].type!=ItemPolicy::StunGun||!Owned(hand,context->hand[hand].ref))return false;
        const auto actor=Resolve(contact.actor);float health=0;unsigned char state=0;
        if(IsHeldCaptive(actor)||!Actor(actor,context->player,health)||!Read(actor+0x5E2,state)||state!=1||
           !ClearPath(Vector(context->headWorld.position)*(1/scale),contact.point,contact.actor)||
           !ClearPath(Vector(context->wristWorld[hand].position)*(1/scale),contact.point,contact.actor))return false;
        Packet packet{};api.ctor(&packet,8,context->playerRef);
        packet.inlineColi=contacts[contact.ticket];packet.coli=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&packet.inlineColi));
        packet.weapon=context->hand[hand].ref;packet.damage=10; // 607FB0 vtable+64 -> 5B1720.
        auto direction=contact.point-Vector(context->wristWorld[hand].position)*(1/scale);
        const float distance=L::Length(direction);if(distance<.0001f)return false;
        Store(direction*(1/distance),packet.inlineColi.delta);
        if(!Live()||!Owned(hand,packet.weapon)||Resolve(contact.actor)!=actor)return false;
        // 63D3DC selects native stungun incapacitation from kind8 + type2F.
        // Native mission notifications, witnesses and victim animation remain intact.
        NativeKnifeThrow::Assault assault;
        const bool captured=NativeKnifeThrow::CaptureAssault(context->player,context->playerRef,contact.actor,context->hand[hand].object,packet.inlineColi.point,assault);
        api.damage(reinterpret_cast<void*>(actor),&packet);
        if(captured){++out->assaultHits;out->assaultSignals+=NativeKnifeThrow::DispatchAssault(assault);}return true;
    }
    bool StrikeFromBehind(std::uintptr_t actor,const Coli& contact){
        float basis[9]{},position[3]{};
        if(context->bodyWorld.valid&&ReadActorWorldRoot(actor,[](auto at,auto& value){return Read(at,value);},basis,position)){
            auto offset=Vector(context->bodyWorld.position)-Vector(position);
            offset.y=0;
            const L::V forward{-basis[0],0,-basis[2]};
            const float distance=L::Length(offset);
            // A side swing can travel across a face. Use the striker's
            // position relative to the victim, independent of swing direction.
            if(distance>.15f*scale&&L::Finite(offset))
                return L::Dot(offset,forward)<-.35f*distance*L::Length(forward);
        }
        unsigned short part=0;
        api.part(reinterpret_cast<void*>(actor),&part,contact.point,contact.delta);
        return L::BodyPart(part)!=L::Region::Face&&(part&0xFF00)==0;
    }
    bool Apply(const L::Impact& impact)override{
        if(!Live()||impact.hand>1||impact.contact.ticket>=used||!Owned(impact.hand,impact.weapon)||
           L::Weapon(impact.type)==L::Family::None||!std::isfinite(impact.damage)||impact.damage<=0||impact.damage>logic.config.maximumDamage)return false;
        const auto family=L::Weapon(impact.type);
        const auto actor=Resolve(impact.contact.actor);float health=0;
        if(IsHeldCaptive(actor)||!Actor(actor,context->player,health)||
           (family!=L::Family::GunButt&&!ClearPath(Vector(context->headWorld.position)*(1/scale),impact.contact.point,impact.contact.actor))||
           !ClearPath(Vector(context->wristWorld[impact.hand].position)*(1/scale),impact.contact.point,impact.contact.actor)||!Live())return false;
        Packet packet{};
        // Same constructor/kind/receiver as native CloseCombatHit at
        // 60F883 / 60F946 / 60F983. No click, no player animation and no direct HP write.
        api.ctor(&packet,8,context->playerRef);packet.inlineColi=contacts[impact.contact.ticket];
        packet.coli=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&packet.inlineColi));
        const auto region=impact.contact.region;
        const bool head=region==L::Region::Head||region==L::Region::Face;
        const bool blunt=family==L::Family::Fist||family==L::Family::GunButt||
            (head&&(family==L::Family::Bat||family==L::Family::Hammer||family==L::Family::Heavy));
        packet.weapon=blunt?0:impact.weapon;
        packet.damage=impact.damage;
        const float physical[3]{impact.velocity.x,impact.velocity.y,impact.velocity.z};L::V velocity{};float values[3]{};
        for(int i=0;i<3;++i){double v=0;for(int j=0;j<3;++j)v+=mapping[i*3+j]*physical[j];values[i]=static_cast<float>(v);}velocity=Vector(values);
        const float speed=L::Length(velocity);if(speed<.01f)return false;Store(velocity*(1/speed),packet.inlineColi.delta);
        if(Resolve(impact.contact.actor)!=actor||!Owned(impact.hand,impact.weapon))return false;
        unsigned char state=1;if(!Read(actor+0x5E2,state))return false;
        NativeKnifeThrow::Assault assault;
        const bool captured=state!=0&&(!blunt||state==1)&&NativeKnifeThrow::CaptureAssault(
            context->player,context->playerRef,impact.contact.actor,context->hand[impact.hand].object,packet.inlineColi.point,assault);
        out->healthBefore=health;
        if(state==0){
            // Same wake + force-at-contact path as a shot into a corpse at
            // 63D774 / 63D795. Never run a new death or damage action on it.
            std::uintptr_t owner=0,modifier=0,ragdoll=0,solver=0,ragdollOwner=0;unsigned char special=0,active=0;
            if(!Read(actor+0x91C,owner)||owner||!Read(actor+0xA3D,special)||(special&0x20)||
               !Slot(actor,0x300,0x237AC0)||!api.wake(reinterpret_cast<void*>(actor),true,true,false)||
               Resolve(impact.contact.actor)!=actor||!Read(actor+0x84,modifier)||!modifier||
               !Read(modifier+0x308,ragdoll)||!ragdoll||!Slot(ragdoll,0,0x172410)||
               !Read(ragdoll+0x238,ragdollOwner)||ragdollOwner!=actor||!Read(ragdoll+0x148,solver)||!solver||
               !Read(ragdoll+0x21B,active)||!active||!Live()||!Owned(impact.hand,impact.weapon))return false;
            // 570DA0 is a ballistic wrapper: it adds upward lift and forwards
            // a large force. Use its solver's contact-distributed impulse
            // directly, at a small bounded strength, without artificial lift.
            std::uintptr_t particles=0;unsigned count=0;
            if(!Read(solver+4,particles)||!particles||!Read(solver+0x10,count)||!count||count>64)return false;
            const float power=std::clamp(impact.speed*.008f,.01f,.045f);
            api.impulse(reinterpret_cast<void*>(solver),packet.inlineColi.point,power,packet.inlineColi.delta);++out->corpseHits;
            out->lastCorpseImpulse=power;
            if(Resolve(impact.contact.actor)==actor)
                api.effect(reinterpret_cast<void*>(actor),packet.inlineColi.point,packet.inlineColi.delta,
                    L::Weapon(impact.type)==L::Family::Blade?3:4);
        }else if(blunt){
            if(state==1){
            std::uintptr_t model=0;
            if(!api.message||!Slot(actor,0x120,0xE7770)||!Read(actor+0x6C,model)||!model)return false;
            const MeleeStunLogic::Actor victim{impact.contact.actor,actor,model};
            ObserveStun();
            if(!Live()||StunState(victim)!=1||!Owned(impact.hand,impact.weapon))return false;
            const bool fist=family==L::Family::Fist;
            const auto stun=stunAccumulation.Hit(StunScene(),victim,fist?L::Family::Fist:L::Family::GunButt,
                region,impact.speed,punchKnockoutSpeed,StrikeFromBehind(actor,packet.inlineColi),!fist||punchKnockout);
            if(!stun.accepted)return false;
            // Keep native witness/attacker attribution. Head contacts use
            // the knockout meter; body contacts also use bounded chip damage.
            packet.damage=head?0:MeleeStunLogic::ChipDamage(health,impact.speed);
            const auto saved=reactionScope;reactionScope={actor,out};
            api.damage(reinterpret_cast<void*>(actor),&packet);reactionScope=saved;
            if(!stun.knockout)Flinch(actor,packet.inlineColi,stun.faceCover);
            if(stun.knockout&&Live()&&StunState(victim)==1&&Slot(actor,0x120,0xE7770)){
                // Native stungun (63D41B) and human-shield release (610FEB)
                // use this same incapacitation event. Request it once, after
                // the last hit event has supplied real attacker attribution.
                stunAccumulation.Requested(victim,stunClock.Now());++out->stunKnockoutRequests;
                api.message(reinterpret_cast<void*>(actor),0x92D,nullptr,0);
                ObserveStun();
            }
            ++out->stunHits;out->stunPercent=stun.percent;
            }else ObserveStun(); // Already unconscious/sleeping: no hit/KO event.
        }else {
            const auto saved=reactionScope;
            // Keep lethal damage's native death path. A nonlethal VR touch
            // must not select the exaggerated full-body limb/head hit pose.
            reactionScope=health>impact.damage+1?ReactionScope{actor,out}:ReactionScope{};
            api.damage(reinterpret_cast<void*>(actor),&packet);reactionScope=saved;
        }
        if(captured){++out->assaultHits;out->assaultSignals+=NativeKnifeThrow::DispatchAssault(assault);}
        // +924 is maximum HP; +928 is current HP (native SubtractHealth 633680).
        out->lastDamage=state&&(!blunt||state==1)?packet.damage:0;
        out->healthAfter=health;if(Resolve(impact.contact.actor)==actor)Read(actor+0x928,out->healthAfter);
        const auto relative=impact.contact.point-Vector(context->headWorld.position)*(1/scale);const float distance=L::Length(relative);
        const float pan=L::Dot(relative,Vector(context->headWorld.basis+6))/std::max(.25f,distance);
        if(MeleeAudio::Play(L::Weapon(impact.type),std::clamp(impact.speed/4.5f,.2f,1.f),pan,distance))++out->audioPlayed;
        out->lastActor=impact.contact.actor;out->lastType=impact.type;out->lastPart=static_cast<unsigned>(impact.contact.region);
        return true;
    }
};

bool PlayStun(Native& native,unsigned hand,DWORD now){
    if(!nativeStunAudioKnown||!native.Live()||hand>1||native.context->hand[hand].type!=ItemPolicy::StunGun||
       !native.Owned(hand,native.context->hand[hand].ref)||!L::Finite(Vector(native.context->wristWorld[hand].position)))return false;
    auto& voice=stunVoice[hand];
    if(voice.checked&&now-voice.attempt<100)return false;
    voice.checked=true;voice.attempt=now;
    std::uintptr_t sys=0,sound=0,table=0,bank=0;unsigned size=0;
    if(!Read(GameAddress::At(executable,0x420820),sys)||!sys||!Read(sys+GameLayout::SystemSoundOffset(),sound)||!sound||
       !Read(sound,table)||table<GameAddress::At(executable,0x340000)||table>=GameAddress::At(executable,0x420000)||
       !Slot(sound,0x118,0xC5E10)||!Slot(sound,0x120,0xC9BF0)||!Slot(sound,0x58,0xC8060)||
       !Read(sound+0x522C,bank)||!bank||!Read(sound+0x5230,size)||size<32||size>8*1024*1024)return false;
    struct Bank {std::uintptr_t sound=0,bank=0,root=0;std::uint64_t scene=0;unsigned size=0,index=0;} ;
    static Bank cached;
    const auto scene=native.context->sceneGeneration?native.context->sceneGeneration:native.context->generation;
    if(cached.sound!=sound||cached.bank!=bank||cached.size!=size||cached.root!=native.root||cached.scene!=scene){
        cached={sound,bank,native.root,scene,size,0};std::vector<unsigned char> bytes(size);SIZE_T count=0;
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(bank),bytes.data(),size,&count)||count!=size)return false;
        constexpr const char* names[]{
            "audio:animations/resources/alllevels/hero/1_person/ub_stab_cc_stungun_01/ub_stab_cc_stungun_01_00#set",
            "audio:animations/resources/alllevels/hero/stab_cc_stungun_01/stab_cc_stungun_01_1_02#set"};
        for(const auto* name:names)if((cached.index=NativeToolSound::FindSet(bytes.data(),bytes.size(),name)))break;
    }
    if(!cached.index||!native.Live()||!native.Owned(hand,native.context->hand[hand].ref))return false;
    if(voice.sound!=sound||voice.bank!=bank||voice.size!=size||voice.index!=cached.index){
        voice.sound=sound;voice.bank=bank;voice.size=size;voice.index=cached.index;voice.voice=0;
    }
    if(voice.voice){
        // SRefToPtr is the native sound manager lookup, not the item REF table.
        // Pending, suspended and playing voices all retain their slot. Wait for
        // its real completion instead of layering short-circuit sets every tick.
        using ResolveSound=void*(__thiscall*)(void*,unsigned);
        const auto object=reinterpret_cast<std::uintptr_t>(reinterpret_cast<ResolveSound>(GameAddress::At(executable,0xC9BF0))(
            reinterpret_cast<void*>(sound),voice.voice));
        if(object){
            unsigned key=0,original=0,state=0,flags=0;
            if(!Read(object+0x7C,key)||key!=voice.voice||!Read(object+0xAC,original)||original!=cached.index||
               !Read(object+0x124,state)||!state||state>12||!Read(object+0x84,flags))return false;
            if((flags&0x4000)||state==1||state==2||state==5||state==8||state==9||state==10)return false;
        }
        voice.voice=0;
    }
    // The set contains the game's seven electrical short-circuit variants,
    // excluding the footsteps, clothing and victim voices of the full stab
    // sequence. A null owner makes these world coordinates, rather than the
    // stale native item root used by an independently tracked hand.
    float position[3]{};std::memcpy(position,native.context->wristWorld[hand].position,12);
    float forward[3]{0,0,1};
    using Add3d=unsigned(__thiscall*)(void*,void*,unsigned,float*,float*);
    const auto ref=reinterpret_cast<Add3d>(GameAddress::At(executable,0xC5E10))(reinterpret_cast<void*>(sound),nullptr,cached.index,forward,position);
    if(ref){voice.voice=ref;voice.tick=now;if(native.out)++native.out->audioPlayed;}
    return ref!=0;
}
void TickStunSound(Native& native,unsigned hand,bool active,DWORD now){
    const bool valid=active&&hand<2&&native.Live()&&native.context->hand[hand].type==ItemPolicy::StunGun&&
        native.Owned(hand,native.context->hand[hand].ref)&&L::Finite(Vector(native.context->wristWorld[hand].position))&&
        L::Finite(Vector(native.context->headWorld.position))&&L::Finite(Vector(native.context->headWorld.basis+6));
    float distance=0,pan=0;
    if(valid){const auto relative=(Vector(native.context->wristWorld[hand].position)-Vector(native.context->headWorld.position))*(1/scale);
        distance=L::Length(relative);pan=L::Dot(relative,Vector(native.context->headWorld.basis+6))/std::max(.25f,distance);}
    bool started=false;
    if(MeleeAudio::TickStun(hand,valid,pan,distance,started)){
        if(started&&native.out)++native.out->audioPlayed;return;
    }
    if(valid)PlayStun(native,hand,now);
}
// Read the render primitive's tight box, not CalcCenSize's expanded sphere.
// Verified against 46C910/46CAB0 and a live kitchen knife: the root is ~52 cm
// wide, while the mesh is only 2.4 cm thick. Unsupported primitives fail closed.
bool PrimitiveBounds(unsigned id,L::V& centre,L::V& half){
    if(!id||id>=0x100000)return false;
    std::uintptr_t primitive=0;if(!Read(GameAddress::At(executable,0x4C3E08)+id*4,primitive)||!primitive)return false;
    unsigned short type=0;if(!Read(primitive+2,type))return false;
    if(type==0||type==1||type==6){unsigned child=0;
        if(!Read(primitive+0x18,child)||!child||child>=0x100000||
           !Read(GameAddress::At(executable,0x4C3E08)+child*4,primitive)||!primitive)return false;
    }else if(type!=7)return false;
    float low[3]{},high[3]{};
    if(!Read(primitive+0x20,low)||!Read(primitive+0x2C,high))return false;
    const auto a=Vector(low),b=Vector(high);if(!L::Finite(a)||!L::Finite(b)||a.x>b.x||a.y>b.y||a.z>b.z)return false;
    centre=(a+b)*(.5f/scale);half=(b-a)*(.5f/scale);return true;
}
L::V Local(const InteractionGame::Transform& pose,L::V world){
    const auto d=(world-Vector(pose.position))*(1/scale);const float v[3]{d.x,d.y,d.z};float local[3]{};
    const unsigned rows[]{6,3,0};for(unsigned i=0;i<3;++i)for(unsigned a=0;a<3;++a)local[i]+=v[a]*pose.basis[rows[i]+a];
    return Vector(local);
}
bool Mesh(std::uintptr_t item,InteractionGame::Transform& transform,L::V& centre,L::V& half){
    std::uintptr_t locator=0,pool=0,array=0;
    if(!Read(item+0x3C,locator)||!Read(GameAddress::At(executable,0x4BA0C0),pool)||!pool||!Read(pool+0xC,pool)||!pool||!Read(pool+0xC,array))return false;
    float longest=0;bool found=false;
    for(unsigned i=0;locator&&i<32;++i){
        unsigned id=0;unsigned short next=0;InteractionGame::Transform pose{};L::V c{},h{};
        if(!Read(locator,pose.basis)||!Read(locator+0x24,pose.position)||!Read(locator+0x68,id)||!Read(locator+0x5E,next))return false;
        if(HandsMath::Detail::Orthonormal(pose.basis,false)&&PrimitiveBounds(id,c,h)){
            const float extent=std::max({h.x,h.y,h.z});
            if(extent>longest&&extent<.9f&&L::Finite(Vector(pose.position))&&L::Length(Vector(pose.position))<150){
                longest=extent;transform=pose;centre=c;half=h;found=true;
            }
        }
        locator=next?array+(next-1u)*0x70u:0;
    }
    return found;
}
bool RootBounds(std::uintptr_t object,InteractionGame::Transform& mesh,L::V& centre,L::V& half){
    std::uintptr_t locator=0;float local[3]{},bounds[3]{};
    if(!Read(object+4,locator)||!locator||!Read(locator+0x30,local)||!Read(locator+0x40,bounds))return false;
    centre=Vector(local)*(1/scale);half=Vector(bounds)*(1/scale);
    mesh={};mesh.basis[2]=mesh.basis[4]=mesh.basis[6]=1;
    return L::Finite(centre)&&L::Finite(half);
}
bool Shape(const InteractionGame::Context& context,unsigned hand,const Hands::Hand& tracking,
           const double mapping[9],const HandsMath::Transform& renderedPose,
           const HandsMath::Transform& renderedWrist,L::Hand& result){
    const auto& item=context.hand[hand];const auto& wrist=context.wristWorld[hand];
    if(!item.valid||!wrist.valid||!HandsMath::Detail::ValidTransform(renderedPose,false))return false;
    const bool firearm=ItemPolicy::Firearm(item.type);
    const bool broadItem=ItemPolicy::BroadProp(item.type);
    auto attachment=wrist;
    if(firearm){
        if(!HandsMath::Detail::ValidTransform(renderedWrist,false))return false;
        std::memcpy(attachment.basis,renderedWrist.rotation,sizeof(attachment.basis));
        std::memcpy(attachment.position,renderedWrist.position,sizeof(attachment.position));
    }
    InteractionGame::Transform model{};model.valid=true;
    std::memcpy(model.basis,renderedPose.rotation,sizeof(model.basis));std::memcpy(model.position,renderedPose.position,sizeof(model.position));
    InteractionGame::Transform mesh{};L::V centre{},half{};
    if(!Mesh(item.object,mesh,centre,half)&&(!broadItem||!RootBounds(item.object,mesh,centre,half)))return false;
    const auto grip=Local(mesh,Local(model,Vector(attachment.position))*scale);
    L::V points[L::MaxPoints]{};
    const auto n=L::StrikePoints(centre,half,grip,points,logic.config.contactRadius,firearm||ItemPolicy::Briefcase(item.type)||broadItem);
    if(!n)return false;
    result.count=n;result.ref=item.ref;result.type=item.type;result.tick=tracking.pose.tick;
    for(unsigned i=0;i<n;++i){
        auto world=World(model,World(mesh,points[i])*(1/scale));
        // The draw attachment and its wrist belong to the same pose. Move
        // that rigid offset to the solved wrist used by this interaction tick.
        if(firearm)world=World(wrist,Local(attachment,world));
        if(L::Length(world-Vector(context.headWorld.position))>2.3f*scale)return false;
        result.world[i]=world*(1/scale);const auto relative=(world-Vector(wrist.position))*(1/scale);
        const float r[3]{relative.x,relative.y,relative.z};float value[3]{};
        for(unsigned a=0;a<3;++a){double v=tracking.pose.position[a];for(unsigned b=0;b<3;++b)v+=mapping[b*3+a]*r[b];value[a]=static_cast<float>(v);}
        result.tracking[i]=Vector(value);
    }
    result.valid=true;return true;
}
float Number(const wchar_t* path,const wchar_t* name,float fallback,float low,float high){wchar_t text[64]{};
    GetPrivateProfileStringW(L"Interaction",name,L"",text,64,path);if(!*text)return fallback;wchar_t* end=nullptr;const float value=std::wcstof(text,&end);
    return end!=text&&!*end&&std::isfinite(value)&&value>=low&&value<=high?value:fallback;
}
} // namespace
bool Initialize(std::uintptr_t exe,const wchar_t* path,float units){
    if(installed.load())return exe==executable;
    executable=exe;if(!exe||!std::isfinite(units)||units<1||units>10000)return false;
    // InteractionGame has already validated the supported EXE SHA256.
    if(!Prefix(0x206090,"56578bf98d77188bcee8")||!Prefix(0x23ED80,"53568bf18a963f0a0000")||
       !Prefix(0x10CE30,"83ec188b4424208b5004")||!Prefix(0xE5BE0,"a1c0a08b0085c07501")||
       !Prefix(0xFD330,"8b41048b503cc1ea0a")||!Prefix(0x33FC0,"8b54240483ec185556")||
       !Prefix(0x237AC0,"83ec0c568bf18b86480a0000")||!Prefix(0x16C690,"83ec0c8b442418d9442414")||
       !Prefix(0x2347E0,"8b54240c56578b7c240c")||
       !Prefix(0x23D210,"a12008820083ec48578bf9")||
       !Prefix(0x2186E0,"568b74240885f60f84b80000008b06"))return false;
    scale=units;api.resolve=reinterpret_cast<Api::Resolve>(GameAddress::At(exe,0xE5BE0));api.ref=reinterpret_cast<Api::Ref>(GameAddress::At(exe,0xE5BC0));
    nativeStunAudioKnown=Prefix(0xC5E10,"8b5424108b01528b54241052")&&Prefix(0xC9BF0,"83c118e9882b0000")&&
        Prefix(0xC8060,"8b54240485d2741b8b812c52000085c0");
    api.collision=reinterpret_cast<Api::Collision>(GameAddress::At(exe,0xFD330));api.part=reinterpret_cast<Api::Part>(GameAddress::At(exe,0x10CE30));
    api.ctor=reinterpret_cast<Api::Ctor>(GameAddress::At(exe,0x206090));api.damage=reinterpret_cast<Api::Damage>(GameAddress::At(exe,0x23ED80));api.flags=reinterpret_cast<Api::Flags>(GameAddress::At(exe,0x33FC0));
    api.itemType=reinterpret_cast<Api::ItemType>(GameAddress::At(exe,0x2186E0));
    api.wake=reinterpret_cast<Api::Wake>(GameAddress::At(exe,0x237AC0));api.impulse=reinterpret_cast<Api::Impulse>(GameAddress::At(exe,0x16C690));api.effect=reinterpret_cast<Api::Effect>(GameAddress::At(exe,0x23D210));
    if(Prefix(0xE7770,"538b5c240856578b7c24148bf1"))api.message=reinterpret_cast<Api::Message>(GameAddress::At(exe,0xE7770));
    logic.config.minimumSpeed=Number(path,L"MeleeMinimumSpeedMetersPerSecond",1.15f,.5f,4);
    logic.config.minimumTravel=Number(path,L"MeleeMinimumTravelMeters",.065f,.03f,.25f);
    logic.config.resetSpeed=std::min(.45f,logic.config.minimumSpeed*.5f);
    logic.config.baseDamage=Number(path,L"MeleeBaseDamage",5,1,50);logic.config.maximumDamage=Number(path,L"MeleeMaximumDamage",30,1,150);
    logic.config.contactRadius=Number(path,L"MeleeContactRadiusMeters",.015f,0,.03f);
    MeleeAudio::Configure(Number(path,L"MeleeImpactVolume",.65f,0,1));
    const bool stunAudioLoaded=MeleeAudio::LoadStunAsset(path);
    const auto features=ModFeatures::LoadBeside(path);
    thrownHitsEnabled=features.thrownItemHits;
    if(Prefix(0x119AE0,"518b442408568bf1508d4c240851")&&Prefix(0x102A80,"56578b7c240c85ff8bf175075f33c05e"))
        api.animation=reinterpret_cast<Api::Animation>(GameAddress::At(exe,0x119AE0));
    // HandsGame verifies and detours StateFit before interaction setup.
    // Private model copies take the detour's native, non-player path.
    if(api.animation&&Prefix(0x189C60,"dd0588e375008bd1d9fa")&&Prefix(0x18CB30,"51568bf18b4608a804")){
        initFaceSample=reinterpret_cast<NativeAnimationSample::Init>(GameAddress::At(exe,0x189C60));
        decodeFaceSample=reinterpret_cast<NativeAnimationSample::Decode>(GameAddress::At(exe,0x18CB30));
        fitFaceSample=reinterpret_cast<NativeAnimationSample::Fit>(GameAddress::At(exe,0x18E150));
    }
    // C_Pain_0 comes from the native actor's localized voice table. Verify
    // the operand that the actor's voice selector itself reads on these builds.
    const auto painRead=GameAddress::At(exe,0x236E89);
    const auto kind=GameAddress::SelectedKind();
    const auto expectedPain=exe+(GameAddress::IsSteam()?0x401CB4:0x402CB4);
    unsigned char painLoad=0;std::uintptr_t painOperand=0;
    if((kind==GameProfile::Kind::Legacy||GameAddress::IsSteam())&&Read(painRead,painLoad)&&painLoad==0xA1&&
       Read(painRead+1,painOperand)&&painOperand==expectedPain&&Prefix(0xC3970,"8b0185c0741d8b0d")&&
       Prefix(0x11D680,"8b810802000085c07503")&&Prefix(0x237440,"8b5424088b016a006a00")){
        facePainCue=painOperand;
        api.voiceSlot=reinterpret_cast<Api::VoiceSlot>(GameAddress::At(exe,0xC3970));
        api.speaking=reinterpret_cast<Api::Speaking>(GameAddress::At(exe,0x11D680));
        api.speech=reinterpret_cast<Api::Speech>(GameAddress::At(exe,0x237440));
    }
    compactReactions=GetPrivateProfileIntW(L"Interaction",L"MeleeCompactReactions",1,path)!=0;
    if(compactReactions){
        auto* target=reinterpret_cast<void*>(GameAddress::At(exe,0x2347E0));
        if(MH_CreateHook(target,reinterpret_cast<void*>(&CompactReaction),reinterpret_cast<void**>(&originalReaction))!=MH_OK)return false;
        if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalReaction=nullptr;return false;}
    }
    MeleeDebugInventory::Initialize(exe,path);
    const auto strikes=PhysicalMeleeSettings::Load(path);enabled=strikes.weapons;installed=true;
    punchEnabled=strikes.punches;gunButtEnabled=strikes.gunButt;
    punchKnockout=GetPrivateProfileIntW(L"Interaction",L"PunchKnockout",1,path)!=0;
    punchKnockoutSpeed=Number(path,L"PunchKnockoutSpeedMetersPerSecond",4.2f,2.f,6.f);
    punchEnabled=punchEnabled&&api.message&&Prefix(0x103210,"80b9e205000002740a8b016a02ff9070050000");
    gunButtEnabled=gunButtEnabled&&api.message&&Prefix(0x103210,"80b9e205000002740a8b016a02ff9070050000");
    disarmEnabled=GetPrivateProfileIntW(L"Interaction",L"GripDisarm",1,path)!=0&&
        Prefix(0x23C8B0,"a13c088200568bf18b88480a000085c9");
    stunEnabled=GetPrivateProfileIntW(L"Interaction",L"ImmersiveStunGun",1,path)!=0;
    AcquireSRWLockExclusive(&statsLock);stats.installed=true;stats.enabled=enabled.load();stats.stunAudioAsset=stunAudioLoaded;
    stats.impactAudioAssets=MeleeAudio::ImpactAssets();
    stats.punchesEnabled=punchEnabled;stats.gunButtEnabled=gunButtEnabled;ReleaseSRWLockExclusive(&statsLock);return true;
}
bool Handles(int type){return installed.load()&&((stunEnabled&&type==ItemPolicy::StunGun)||(enabled.load()&&L::Weapon(type)!=L::Family::None&&!ItemPolicy::Firearm(type)));}
unsigned Disarm(const InteractionGame::Context& context,bool allowed,const bool (&grip)[2],const bool (&available)[2]){
    static std::uintptr_t hero=0;static std::uint64_t scene=0;static unsigned calibration=0;static bool down[2]{};
    const bool same=hero==context.player&&scene==context.sceneGeneration&&calibration==context.calibration;
    hero=context.player;scene=context.sceneGeneration;calibration=context.calibration;
    unsigned pressed=0;for(unsigned h=0;h<2;++h){if(same&&!down[h]&&grip[h])pressed|=1u<<h;down[h]=grip[h];}
    if(!installed.load()||!disarmEnabled||!allowed||!context.gameplay||!context.supported||context.busy||
       context.gameThread!=GetCurrentThreadId())return 0;
    Stats next=Snapshot();Native native;native.context=&context;native.out=&next;
    if(!Scene(context.player,native.root)||!native.Live())return 0;
    for(unsigned h=0;h<2;++h)if((pressed&(1u<<h))&&available[h]&&context.wristWorld[h].valid&&native.Owned(h,L::FistRef(h))){
        const auto& wrist=context.wristWorld[h];const auto palm=HandPalm::Center<L::V>(wrist.basis,wrist.position,scale);
        const auto forward=Vector(wrist.basis);Coli hit{};
        if(!native.Trace(palm-forward*.03f,palm+forward*.22f,hit))continue;
        auto actor=Resolve(hit.ref);float health=0;bool itemContact=false;
        if(!Actor(actor,context.player,health)){unsigned owner=0;
            if(!Read(actor+0x58,owner)||!owner)continue;actor=Resolve(owner);itemContact=true;
            if(!Actor(actor,context.player,health))continue;
        }
        unsigned char state=0;std::uintptr_t table=0,get=0;
        if(!Read(actor+0x5E2,state)||state!=1||!Read(actor,table)||!Read(table+0x4C4,get)||
           get<GameAddress::At(executable,0x1000)||get>=GameAddress::At(executable,0x340000))continue;
        using Get=std::uintptr_t(__thiscall*)(void*);
        const auto gun=reinterpret_cast<Get>(get)(reinterpret_cast<void*>(actor));
        if(!gun||!api.ref)continue;const unsigned gunRef=api.ref(reinterpret_cast<void*>(gun));
        unsigned owner=0,templ=0;int type=0;
        if(!gunRef||Resolve(gunRef)!=gun||!Read(gun+0x58,owner)||Resolve(owner)!=actor||
           !Read(gun+0x50,templ)||!Read(Resolve(templ)+0x160,type)||!ItemPolicy::Firearm(type))continue;
        if(itemContact&&hit.ref!=gunRef)continue;
        if(!itemContact){unsigned short part=0;float direction[3]{};Store(forward,direction);
            api.part(reinterpret_cast<void*>(actor),&part,hit.point,direction);
            if(L::BodyPart(part)!=L::Region::Hand&&L::BodyPart(part)!=L::Region::Arm)continue;
        }
        if(!native.Live()||!native.Owned(h,L::FistRef(h))||Resolve(gunRef)!=gun)continue;
        // Some NPC drop paths strip the receiver while removing the actor's
        // attachment. Preserve only a verified loaded state of this exact gun.
        int loaded=0;unsigned char chamber=0;std::uintptr_t weaponTable=0,setCount=0,setChamber=0;
        const bool loadedBefore=Read(gun+0x94,loaded)&&loaded>0&&loaded<=101&&
            Read(gun+0x98,chamber)&&chamber<=1&&Read(gun,weaponTable)&&Read(weaponTable+0x2F4,setCount)&&
            setCount==GameAddress::At(executable,0x2D1350)&&Read(weaponTable+0x2EC,setChamber)&&
            setChamber==GameAddress::At(executable,0x10FAE0);
        using Drop=void(__thiscall*)(void*);reinterpret_cast<Drop>(GameAddress::At(executable,0x23C8B0))(reinterpret_cast<void*>(actor));
        // The native NPC callback drops the exact instance and notifies the
        // mission. Acquire it through the ordinary acknowledged hand receipt.
        if(Resolve(gunRef)==gun&&Read(gun+0x58,owner)&&!owner&&
           InteractionGame::QueueMenuPickup(context.player,gun,0,h)){
            int after=0;std::uintptr_t liveTable=0;
            if(loadedBefore&&native.Live()&&Read(gun,liveTable)&&liveTable==weaponTable&&Read(gun+0x94,after)&&!after){
                reinterpret_cast<void(__thiscall*)(void*,int)>(setCount)(reinterpret_cast<void*>(gun),loaded);
                reinterpret_cast<void(__thiscall*)(void*,bool)>(setChamber)(reinterpret_cast<void*>(gun),chamber!=0);
            }
            return 1u<<h;
        }
    }
    return 0;
}
FlightShape ThrownShape(std::uintptr_t object){
    FlightShape shape{};
    InteractionGame::Transform mesh{};L::V centre{},half{};
    if(!Mesh(object,mesh,centre,half)&&!RootBounds(object,mesh,centre,half))return shape;
    if(!L::Finite(centre)||!L::Finite(half)||L::Length(centre)>1.5f)return shape;
    const float extents[]{half.x,half.y,half.z};
    const auto largest=unsigned(std::max_element(extents,extents+3)-extents);
    if(extents[largest]<.018f||extents[largest]>.90f||std::min({half.x,half.y,half.z})<0)return shape;
    float axis[3]{};axis[largest]=extents[largest]+.008f;
    const auto origin=Vector(mesh.position)*(1/scale);
    Store(World(mesh,centre-Vector(axis))*(1/scale),shape.axis[0]);
    Store(World(mesh,centre+Vector(axis))*(1/scale),shape.axis[1]);
    unsigned side=0;
    for(unsigned i=0;i<3;++i)if(i!=largest){
        float v[3]{};v[i]=extents[i]>.013f?extents[i]*.87f:0;
        Store(World(mesh,Vector(v))*(1/scale)-origin,shape.side[side++]);
    }
    shape.extended=true;
    return shape;
}
bool ThrownContact(const InteractionGame::Context& context,unsigned ref,std::uintptr_t object,bool geometry,
                   const InteractionGame::Transform& from,const InteractionGame::Transform& to,float seconds,const FlightShape& shape){
    if(!thrownHitsEnabled)return false;
    if(!installed.load()||!context.gameplay||!context.supported||context.busy||
       context.gameThread!=GetCurrentThreadId()||thread!=GetCurrentThreadId()||
       !ref||Resolve(ref)!=object||!(seconds>=.002f&&seconds<=.1f)||!from.valid||!to.valid)return false;
    auto unowned=[&](){unsigned owner=1,state=0;
        return Resolve(ref)==object&&context.hand[0].ref!=ref&&context.hand[1].ref!=ref&&
            (geometry||(Read(object+0x58,owner)&&!owner&&Read(object+0x4C,state)&&state==1));};
    if(!unowned())return false;
    // Coin is a general ZHM3Item, not ZItemWeapon: template+160 is NOT its
    // type. The stock RTTI dispatcher handles both layouts through their own
    // virtual getters. Raw magazine/prop geometry is not a native item.
    int type=-1;
    if(!geometry){if(!api.itemType)return false;type=api.itemType(reinterpret_cast<void*>(object));}
    // Coins retain only their stock physics/sound distraction. Do not trace
    // NPC contacts, construct hit packets, animate, stun or report an assault.
    if(ItemPolicy::DistractionThrow(type))return false;
    const bool broad=ItemPolicy::BroadProp(type);
    Stats next=Snapshot();Native native;native.context=&context;native.out=&next;native.excludedObject=object;
    if(!Scene(context.player,native.root)||!native.Live())return false;
    const auto a=Vector(from.position)*(1/scale),b=Vector(to.position)*(1/scale),delta=b-a;
    const float travel=L::Length(delta);
    if(!L::Finite(a)||!L::Finite(b)||travel>1.5f)return false;
    Coli hit{};hit.fraction=2;
    std::uintptr_t actor=0;float health=0,speed=0;L::V direction{};
    const auto probe=[&](L::V start,L::V end,L::V motion,bool crossSection){
        const float distance=L::Length(motion),physicalSpeed=distance/seconds;
        const float span=L::Length(end-start);
        if(span<.005f||span>1.5f||physicalSpeed<(broad?1.05f:1.5f)||physicalSpeed>(shape.extended?30.f:12.f))return;
        Coli contact{};
        if(!native.Trace(start,end+(end-start)*(.015f/span),contact)||!contact.ref||contact.ref==ref)return;
        const float fraction=crossSection?1.f:contact.fraction;
        if(fraction>=hit.fraction)return;
        const auto victim=Resolve(contact.ref);float hp=0;unsigned char state=0;
        if(native.IsHeldCaptive(victim)||!Actor(victim,context.player,hp)||!Read(victim+0x5E2,state)||state!=1)return;
        // A barrel on the far side of a wall should not hit through it.
        if(shape.extended&&!native.ClearPath(a+delta*fraction,Vector(contact.point)*(1/scale),contact.ref))return;
        hit=contact;hit.fraction=fraction;actor=victim;health=hp;direction=motion*(1/distance);speed=std::min(physicalSpeed,12.f);
    };
    probe(a,b,delta,false);
    if(shape.extended){
        const auto rear=Vector(shape.axis[0]),front=Vector(shape.axis[1]);
        const auto beginRear=World(from,rear)*(1/scale),beginFront=World(from,front)*(1/scale);
        const auto endRear=World(to,rear)*(1/scale),endFront=World(to,front)*(1/scale);
        const auto rearMotion=endRear-beginRear,frontMotion=endFront-beginFront;
        const unsigned segments=L::Length(front-rear)>.40f?6u:3u;
        for(unsigned i=0;i<=segments;++i){
            const float along=float(i)/segments;
            const auto start=beginRear+(beginFront-beginRear)*along,end=endRear+(endFront-endRear)*along;
            probe(start,end,end-start,false);
        }
        // The axis alone misses an edge of a plate, cake or wide tool.
        for(const auto& edge:shape.side){
            const auto width=Vector(edge);
            if(L::Length(width)<.014f)continue;
            for(float along:{.25f,.75f})for(float sign:{-1.f,1.f}){
                const auto local=rear+(front-rear)*along+width*sign;
                const auto start=World(from,local)*(1/scale),end=World(to,local)*(1/scale);
                probe(start,end,end-start,false);
            }
            if(broad)for(float along:{.06f,.5f,.94f})for(float sign:{-1.f,1.f}){
                const auto local=rear+(front-rear)*along+width*(sign*(along==.5f?1.f:.68f));
                const auto start=World(from,local)*(1/scale),end=World(to,local)*(1/scale);
                probe(start,end,end-start,false);
            }
        }
        if(!actor)probe(endRear,endFront,L::Length(rearMotion)>L::Length(frontMotion)?rearMotion:frontMotion,true);
    }
    if(!actor||!native.Live()||!unowned())return false;
    Packet packet{};api.ctor(&packet,8,context.playerRef);packet.coli=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&packet.inlineColi));
    packet.inlineColi=hit;Store(direction,packet.inlineColi.delta);
    // Use the native kind-8 receiver. The item's own attack animation remains
    // independent of the effect of its thrown mesh.
    packet.weapon=0;packet.damage=MeleeStunLogic::ChipDamage(health,speed);
    MeleeStunLogic::Result stun{};MeleeStunLogic::Actor victim{};
    L::Region region=L::Region::Unknown;bool faceThrow=false;
    {
        std::uintptr_t model=0;unsigned short part=0;
        if(!Read(actor+0x6C,model)||!model||!api.message||!Slot(actor,0x120,0xE7770))return false;
        victim={hit.ref,actor,model};native.ObserveStun();
        api.part(reinterpret_cast<void*>(actor),&part,hit.point,packet.inlineColi.delta);
        region=L::BodyPart(part);if(region==L::Region::Unknown)region=L::Region::Torso;
        const bool head=region==L::Region::Head||region==L::Region::Face;
        const auto family=L::Weapon(type);
        if(family==L::Family::Blade){
            packet.damage=L::Damage(logic.config,family,region,direction*speed);
            if(packet.damage<=0)return false;
        }else{
            const bool heavy=ItemPolicy::LargeMelee(type)||ItemPolicy::Briefcase(type)||type==4||type==6||type==7||
                (ItemPolicy::Firearm(type)&&!ItemPolicy::CompactSmg(type)&&(type>=0x15&&type<=0x1f));
            bool rear=head&&region!=L::Region::Face&&(part&0xFF00)==0;
            float basis[9]{},position[3]{};
            if(region==L::Region::Head&&ReadActorWorldRoot(actor,[](std::uintptr_t at,auto& value){return Read(at,value);},basis,position)){
                const auto forward=L::V{-basis[0],0,-basis[2]};
                rear=L::Dot(direction,forward)>.55f*L::Length(forward);
            }
            faceThrow=head&&!heavy&&!rear;
            stun=stunAccumulation.Throw(native.StunScene(),victim,region,speed,punchKnockoutSpeed,heavy,rear);
            if(!stun.accepted)return false;
            if(head)packet.damage=0;
        }
    }
    NativeKnifeThrow::Assault assault;
    const bool captured=NativeKnifeThrow::CaptureAssault(context.player,context.playerRef,hit.ref,object,hit.point,assault);
    const auto saved=reactionScope;reactionScope={actor,&next};next.healthBefore=health;
    if(!faceThrow||stun.knockout)api.damage(reinterpret_cast<void*>(actor),&packet);
    reactionScope=saved;
    if(stun.knockout&&native.Live()&&native.StunState(victim)==1&&Slot(actor,0x120,0xE7770)){
        stunAccumulation.Requested(victim,stunClock.Now());++next.stunKnockoutRequests;
        api.message(reinterpret_cast<void*>(actor),0x92D,nullptr,0);native.ObserveStun();
    }
    if(stun.accepted){++next.stunHits;next.stunPercent=stun.percent;}
    if(captured){++next.assaultHits;next.assaultSignals+=NativeKnifeThrow::DispatchAssault(assault);}
    if(!stun.knockout)native.Flinch(actor,packet.inlineColi,stun.faceCover);
    next.healthAfter=health;if(Resolve(hit.ref)==actor)Read(actor+0x928,next.healthAfter);
    const auto relative=Vector(hit.point)*(1/scale)-Vector(context.headWorld.position)*(1/scale);
    const float audibleDistance=L::Length(relative),pan=L::Dot(relative,Vector(context.headWorld.basis+6))/std::max(.25f,audibleDistance);
    if(MeleeAudio::Play(L::Family::GunButt,std::clamp(speed/4.5f,.2f,1.f),pan,audibleDistance))++next.audioPlayed;
    ++next.hits;next.lastActor=hit.ref;next.lastType=type>=0?type:-48;next.lastPart=static_cast<unsigned>(region);next.lastSpeed=speed;next.lastDamage=packet.damage;
    AcquireSRWLockExclusive(&statsLock);stats=next;ReleaseSRWLockExclusive(&statsLock);return true;
}
void Capture(const HandsGame::Context& context,std::uint32_t calibration,const std::uint32_t (&refs)[2],
             const HandsMath::Transform (&poses)[2]){
    if(!installed.load())return;
    RenderCache next{};next.player=context.player;next.calibration=calibration;next.tick=GetTickCount();
    for(unsigned h=0;h<2;++h){
        next.refs[h]=refs[h];next.poses[h]=poses[h];next.wrists[h]=context.wrist[h];next.valid[h]=refs[h]!=0;
    }
    AcquireSRWLockExclusive(&renderLock);next.samples=rendered.samples+next.valid[0]+next.valid[1];rendered=next;ReleaseSRWLockExclusive(&renderLock);
}
bool WallTip(std::uintptr_t player,std::uint64_t scene,unsigned hand,std::uint32_t ref,std::uintptr_t object,
             std::uint32_t now,const float wristBasis[9],float offset[3]){
    if(hand>1||!ref||!object)return false;
    HandsMath::Transform model{},wrist{};
    AcquireSRWLockShared(&renderLock);
    const bool fresh=rendered.player==player&&now-rendered.tick<=100&&rendered.valid[hand]&&rendered.refs[hand]==ref;
    if(fresh){model=rendered.poses[hand];wrist=rendered.wrists[hand];}
    ReleaseSRWLockShared(&renderLock);
    if(!fresh||!HandsMath::Detail::ValidTransform(wrist,false))return false;
    struct Cache {
        std::uint64_t scene=0;std::uintptr_t object=0;std::uint32_t ref=0;
        InteractionGame::Transform mesh{};L::V centre{},half{};std::uint32_t checked=0;bool valid=false;
    };
    static Cache caches[2];
    auto& cached=caches[hand];
    if(cached.scene!=scene||cached.ref!=ref||cached.object!=object||(!cached.valid&&now-cached.checked>=250)){
        cached={};cached.scene=scene;cached.ref=ref;cached.object=object;
        cached.checked=now;cached.valid=Mesh(object,cached.mesh,cached.centre,cached.half);
    }
    if(!cached.valid)return false;
    InteractionGame::Transform prop{},handPose{};
    std::memcpy(prop.basis,model.rotation,sizeof(prop.basis));std::memcpy(prop.position,model.position,sizeof(prop.position));
    std::memcpy(handPose.basis,wrist.rotation,sizeof(handPose.basis));std::memcpy(handPose.position,wrist.position,sizeof(handPose.position));
    const auto grip=Local(cached.mesh,Local(prop,Vector(wrist.position))*scale);
    L::V points[L::MaxPoints]{};
    const auto count=L::StrikePoints(cached.centre,cached.half,grip,points,0);
    // Use the authored mesh end farthest from the attachment. Reorient its
    // wrist-local offset to the current tracked pose before testing the wall.
    L::V farthest{};float distance=0;
    for(unsigned i=0;i<count;++i){
        const auto delta=points[i]-grip;const float squared=L::Dot(delta,delta);
        if(squared>distance){farthest=points[i];distance=squared;}
    }
    if(distance<.01f||distance>2.25f)return false;
    const auto local=Local(handPose,World(prop,World(cached.mesh,farthest)*(1/scale)));
    for(unsigned a=0;a<3;++a)offset[a]=(wristBasis[6+a]*local.x+wristBasis[3+a]*local.y+wristBasis[a]*local.z)*scale;
    return L::Finite(Vector(offset));
}
void Tick(const InteractionGame::Context& context,const Hands::TrackingFrame& tracking,const Hands::Pose& neutral,
          bool allowed,const bool (&grip)[2],const bool (&valid)[2]){
    if(!installed.load())return;
    if(!context.gameThread||context.gameThread!=GetCurrentThreadId()||(thread&&thread!=context.gameThread))return;
    thread=context.gameThread;
    MeleeDebugInventory::Tick(context);
    Stats next=Snapshot();++next.frames;next.assaultSignals+=NativeKnifeThrow::TickAssaults(GetTickCount());
    AcquireSRWLockShared(&renderLock);const auto render=rendered;ReleaseSRWLockShared(&renderLock);next.renderSamples=render.samples;
    Native native;native.context=&context;native.out=&next;
    L::Frame frame;frame.player=context.player;frame.generation=context.generation;frame.calibration=context.calibration;frame.gameFrame=context.gameFrame;frame.tick=GetTickCount();
    const bool nativeAllowed=allowed&&context.gameplay&&context.supported&&!context.busy&&tracking.present&&tracking.mounted&&
        frame.tick-tracking.tick<=100&&context.headWorld.valid&&context.bodyWorld.valid&&
        HandsMath::TrackingToWorld(context.bodyWorld.basis,neutral.rotation,native.mapping)&&Scene(context.player,native.root);
    stunClock.Sample(frame.tick,nativeAllowed);
    if(nativeAllowed)native.ObserveStun();
    frame.allowed=(enabled.load()||punchEnabled||gunButtEnabled)&&nativeAllowed;
    for(unsigned h=0;h<2;++h){
        const bool active=stunTrigger[h].Update(stunEnabled&&nativeAllowed&&valid[h]&&grip[h]&&
            context.hand[h].type==ItemPolicy::StunGun&&native.Owned(h,context.hand[h].ref),
            context.player,context.sceneGeneration?context.sceneGeneration:context.generation,context.hand[h].ref,tracking.hands[h].trigger);
        auto& voice=stunVoice[h];
        const auto scene=context.sceneGeneration?context.sceneGeneration:context.generation;
        if(voice.player!=context.player||voice.root!=native.root||voice.scene!=scene||voice.ref!=context.hand[h].ref){
            bool started=false;MeleeAudio::TickStun(h,false,0,0,started);
            voice={};voice.player=context.player;voice.root=native.root;voice.scene=scene;voice.ref=context.hand[h].ref;
        }
        TickStunSound(native,h,active,frame.tick);
        if(!active){stunContacts[h]={};continue;}
        if(render.player!=context.player||render.calibration!=context.calibration||frame.tick-render.tick>100||
           !render.valid[h]||render.refs[h]!=context.hand[h].ref)continue;
        L::Hand shape{};if(!Shape(context,h,tracking.hands[h],native.mapping,render.poses[h],render.wrists[h],shape))continue;
        for(unsigned p=0;p<shape.count;++p){
            const auto from=Vector(context.wristWorld[h].position)*(1/scale),delta=shape.world[p]-from;
            const float length=L::Length(delta);if(length<.005f)continue;
            const auto contact=native.Cast(h,from,shape.world[p]+delta*(.012f/length));
            if(!contact.actor)continue;
            if((stunContacts[h].ref!=contact.actor||frame.tick-stunContacts[h].tick>=1000)&&native.Stun(h,contact)){
                stunContacts[h]={contact.actor,frame.tick};++next.hits;
            }break;
        }
    }
    if(frame.allowed)for(unsigned h=0;h<2;++h){
        const auto& item=context.hand[h];
        const bool firearmStrike=ItemPolicy::Firearm(item.type)||ItemPolicy::Briefcase(item.type);
        if(!valid[h]||!grip[h]||L::Weapon(item.type)==L::Family::None||
           !(firearmStrike?gunButtEnabled:enabled.load())||!native.Owned(h,item.ref))continue;
        if(render.player!=context.player||render.calibration!=context.calibration||frame.tick-render.tick>100||
           !render.valid[h]||render.refs[h]!=item.ref){++next.renderRejected;continue;}
        if(Shape(context,h,tracking.hands[h],native.mapping,render.poses[h],render.wrists[h],frame.hands[h])){frame.hands[h].gripping=true;++next.shapes;}
        else ++next.shapeRejected;
    }
    if(frame.allowed&&punchEnabled)for(unsigned h=0;h<2;++h)if(valid[h]&&grip[h]&&!context.hand[h].ref&&context.wristWorld[h].valid&&native.Owned(h,L::FistRef(h))){
        auto& fist=frame.hands[h];fist.valid=fist.gripping=true;fist.ref=L::FistRef(h);fist.type=L::FistType;
        fist.tick=tracking.hands[h].pose.tick;fist.count=3;
        const auto& wrist=context.wristWorld[h];const auto center=HandPalm::Center<L::V>(wrist.basis,wrist.position,scale);
        for(unsigned i=0;i<3;++i){const float lateral=(int(i)-1)*.025f;
            fist.world[i]=center+Vector(wrist.basis+6)*lateral;
            const auto relative=fist.world[i]-Vector(wrist.position)*(1/scale);
            const float r[3]{relative.x,relative.y,relative.z};float value[3]{};
            for(unsigned a=0;a<3;++a){double v=tracking.hands[h].pose.position[a];for(unsigned q=0;q<3;++q)v+=native.mapping[q*3+a]*r[q];value[a]=float(v);}
            fist.tracking[i]=Vector(value);
        }
    }
    for(unsigned h=0;h<2;++h){
        auto& strike=frame.hands[h];
        const auto family=L::Weapon(strike.type);
        if(!strike.valid||(family!=L::Family::Fist&&family!=L::Family::GunButt))continue;
        if(!tracking.head.positionValid||frame.tick-tracking.head.tick>100){strike.valid=false;continue;}
        const auto& pose=tracking.hands[h].pose;
        strike.wrist=Vector(pose.position);
        strike.wristFromHead=strike.wrist-Vector(tracking.head.position);
        if(family==L::Family::GunButt&&pose.orientationValid&&HandsMath::Detail::Orthonormal(pose.rotation,true)){
            strike.wristOriented=true;
            for(unsigned a=0;a<3;++a)
                strike.wristAxes[a]={pose.rotation[a],pose.rotation[3+a],pose.rotation[6+a]};
        }
    }
    const auto result=logic.Tick(frame,native);next.swings+=result.swings;next.hits+=result.hits;next.blocked+=result.blocked;next.rejected+=result.rejected;
    if(result.hits)next.lastSpeed=result.speed; // Apply records actual native damage.
    AcquireSRWLockExclusive(&statsLock);stats=next;ReleaseSRWLockExclusive(&statsLock);
}
bool FaceReactionPose(std::uintptr_t model,CaptiveAnimation::Overlay& overlay){
    if(thread!=GetCurrentThreadId())return false;
    for(auto& reaction:faceReactions){
        const auto actor=reaction.actor;
        if(!actor.ref||actor.model!=model)continue;
        constexpr unsigned duration=(FaceKeys-1)*FaceIntervalMs;
        const auto wallElapsed=GetTickCount()-reaction.started;
        std::uintptr_t liveModel=0;
        unsigned char state=0;
        if(wallElapsed>=duration||Resolve(actor.ref)!=actor.object||
           !Read(actor.object+0x6C,liveModel)||liveModel!=model||!Read(actor.object+0x5E2,state)||state!=1){
            reaction.actor={};
            return false;
        }
        // Apply one phase to every palette built in the current game frame.
        std::uintptr_t system=0;
        std::uint32_t frame=0;
        if(!Read(GameAddress::At(executable,0x420820),system)||!system||!Read(system+0x48,frame)||
           frame!=reaction.frame||!reaction.elapsed){
            reaction.frame=frame;
            reaction.elapsed=wallElapsed;
        }
        const auto elapsed=reaction.elapsed;
        const auto segment=elapsed/FaceIntervalMs;
        const float weight=std::min({1.f,elapsed/100.f,(duration-elapsed)/300.f});
        overlay={&reaction.keys[segment],&reaction.keys[segment+1],float(elapsed%FaceIntervalMs)/FaceIntervalMs,weight};
        return weight>0;
    }
    return false;
}
Stats Snapshot(){AcquireSRWLockShared(&statsLock);const auto copy=stats;ReleaseSRWLockShared(&statsLock);return copy;}
}
