#include "physical_melee.cpp"
#include <cassert>
#include <cstdio>
#include <cstring>
namespace HandsGame {bool ReadHeldRenderPose(const Context&,unsigned,std::uint32_t&,HandsMath::Transform&){return false;}}
namespace InteractionGame {unsigned disarmPickups=0;bool QueueMenuPickup(std::uintptr_t,std::uintptr_t,std::uintptr_t,int hand){assert(hand==1);++disarmPickups;return true;}}
namespace MeleeAudio {
bool pcmAsset=false,pcmStarts=false,lastStunActive=false;unsigned pcmCalls=0;
void Configure(float){} bool LoadStunAsset(const wchar_t*){return pcmAsset;}
unsigned ImpactAssets(){return 0;}
bool TickStun(unsigned hand,bool active,float pan,float distance,bool& started){
    assert(hand<2&&std::isfinite(pan)&&std::isfinite(distance));++pcmCalls;lastStunActive=active;
    started=pcmAsset&&pcmStarts&&active;return pcmAsset;
}
bool Play(PhysicalMeleeLogic::Family,float,float,float){return true;}}
namespace MeleeDebugInventory {void Initialize(std::uintptr_t,const wchar_t*){}void Tick(const InteractionGame::Context&){} }
namespace NativeKnifeThrow {
unsigned capturedAssaults=0,dispatchedAssaults=0;
bool CaptureAssault(std::uintptr_t player,unsigned source,unsigned victim,std::uintptr_t,const float*,Assault& receipt){
    assert(player&&source==1&&victim==3);receipt={};receipt.playerRef=source;receipt.victimRef=victim;++capturedAssaults;return true;
}
unsigned DispatchAssault(Assault& receipt){assert(!receipt.consumed&&receipt.playerRef==1&&receipt.victimRef==3);receipt.consumed=true;++dispatchedAssaults;return 1;}
unsigned TickAssaults(std::uint32_t){return 0;}
}
using namespace PhysicalMelee;
namespace {
template<class T> void Put(void* p,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(p)+off,&value,sizeof(value));}
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
unsigned char player[0x1100]{},weapon[0x100]{},actor[0xB60]{},model[0x340]{},root[8]{},data[0xB00]{},sys[0xB20]{},engine[0xC0]{};
unsigned char nativeSound[0x5240]{},nativeBank[512]{},nativeVoice[0x130]{};unsigned nativeSoundPlays=0;
bool nativeVoiceAlive=true;unsigned nativeSoundLookups=0;
unsigned char playerGeom[0x70]{},weaponGeom[0x70]{},actorWorld[0x60]{},child[0x70]{},primitive[0x60]{},poolTop[0x10]{},pool[0x20]{};
unsigned char rootTable[0x300]{},actorTable[0x700]{};
unsigned char gunTemplate[0x170]{};bool gunContact=false;unsigned disarmCalls=0;
int thrownType=6;unsigned thrownTypeQueries=0;
int __cdecl ThrownType(void* object){assert(object==weapon);++thrownTypeQueries;return thrownType;}
unsigned char ragdoll[0x260]{},ragdollTable[4]{},solver[0x20]{};unsigned impulses=0,effects=0;
bool alive=true,occluded=false,wall=false,muzzleOnly=false,trayEdgeOnly=false;unsigned damageCalls=0,flagCalls=0,castCalls=0;
unsigned short bodyPart=2;bool punching=false;unsigned knockouts=0,knockoutEvents=0,hitNotifications=0;
bool deferKnockout=false;
unsigned flinches=0,faceAnimations=0,faceFallbacks=0;unsigned char hurtAnimation[64]{};
bool missingDirectional=false,rejectAnimation=false,missingPacify=false;
unsigned faceVoiceStarts=0;bool faceVoicePlaying=false;
unsigned __attribute__((thiscall)) FaceVoiceSlot(void* bank,unsigned cue){assert(bank==actor+0x20C&&cue==15);return 45;}
bool __attribute__((thiscall)) FaceSpeaking(void* p){assert(p==actor);return faceVoicePlaying;}
unsigned __attribute__((thiscall)) FaceSpeech(void* p,unsigned line,int flags){
    assert(p==actor&&line==45&&!flags);++faceVoiceStarts;return 1;
}
void* __attribute__((thiscall)) Animation(void* p,const char* name){
    assert(p==actor&&actor[0x5E2]==1&&name);
    if(std::strcmp(name,"/CloseCombat/Pacify_Ambient_01")==0){++faceAnimations;return missingPacify?nullptr:hurtAnimation;}
    if(std::strcmp(name,"/CloseCombat/Pacify_Front_01")==0){++faceFallbacks;return hurtAnimation;}
    const bool directional=name==reinterpret_cast<const char*>(executable+0x38F1A4)||
        name==reinterpret_cast<const char*>(executable+0x38F1B4)||std::strcmp(name,"original")==0;
    assert(directional||std::strcmp(name,"/Hit/UB_Hit_Torso")==0);
    return missingDirectional&&directional?nullptr:hurtAnimation;
}
std::uintptr_t __attribute__((thiscall)) PlayAnimation(void* p,void* animation,unsigned flags,float start,float end,float speed){
    assert(p==actor&&actor[0x5E2]==1&&animation==hurtAnimation&&start==0&&speed==1);
    assert((flags==1||flags==0x8001)&&end==-1);
    if(rejectAnimation)return 0;++flinches;return Ptr(hurtAnimation);
}
void __attribute__((thiscall)) Knockout(void* p){assert(p==actor);actor[0x5E2]=2;++knockouts;}
void __attribute__((thiscall)) KnockoutEvent(void* p,unsigned event,void* payload,unsigned flags){
    assert(p==actor&&event==0x92D&&!payload&&!flags&&actor[0x5E2]==1);++knockoutEvents;
    if(!deferKnockout)Knockout(p);
}
const char* __attribute__((thiscall)) OriginalReaction(void*,const unsigned short*,bool,unsigned* flags){*flags=0x8001;return "original";}
void* __cdecl Lookup(unsigned ref){return ref==1?player:ref==2?weapon:ref==3&&alive?actor:ref==5?gunTemplate:nullptr;}
unsigned __thiscall Reference(void* p){return p==weapon?2:p==actor?3:0;}
std::uintptr_t __thiscall Gun(void* p){assert(p==actor);return Ptr(weapon);}
void __thiscall DisarmNative(void* p){assert(p==actor);Put(weapon,0x58,0u);Put(actor,0x3A8,0u);++disarmCalls;}
void __attribute__((thiscall)) Flags(void* p,unsigned add,unsigned remove){unsigned f=0;std::memcpy(&f,static_cast<char*>(p)+0x3C,4);Put(p,0x3C,(f|add)&~remove);++flagCalls;}
bool __attribute__((thiscall)) Collision(void* p,Coli* hit,int a,int b,int c,bool d,bool e){
    assert(p==root&&a==0&&b==0x16&&c==-1&&d&&e);++castCalls;
    unsigned pf=0,wf=0;Read(Ptr(playerGeom)+0x3C,pf);Read(Ptr(weaponGeom)+0x3C,wf);assert(!(pf&2)&&(punching||!(wf&2)));
    if(muzzleOnly&&(hit->origin[2]<65.f||hit->delta[0]<9.f))return false;
    if(trayEdgeOnly&&(hit->origin[2]<16.f||hit->delta[0]<9.f))return false;
    if(hit->origin[0]<0&&!occluded&&!gunContact)return false;
    hit->fraction=.5f;hit->ref=(wall||occluded)?4u:gunContact?2u:3u;
    for(unsigned i=0;i<3;++i)hit->point[i]=hit->origin[i]+hit->delta[i]*.5f;
    return true;
}
bool TestThrow(const InteractionGame::Context& context,unsigned ref,std::uintptr_t object,bool geometry,
               const float start[3],const float end[3],float speed,const FlightShape& shape={}){
    InteractionGame::Transform a{},b{};
    a.valid=b.valid=true;
    a.basis[2]=a.basis[4]=a.basis[6]=b.basis[2]=b.basis[4]=b.basis[6]=1;
    std::memcpy(a.position,start,12);std::memcpy(b.position,end,12);
    const auto elapsed=L::Length(Vector(end)-Vector(start))/scale/speed;
    return ThrownContact(context,ref,object,geometry,a,b,elapsed,shape);
}
unsigned short* __attribute__((thiscall)) Part(void* p,unsigned short* out,const float* point,const float* direction){
    assert(p==actor&&point[0]>=4.99f&&point[0]<=5.76f&&std::fabs(direction[0]-1)<.001f);*out=bodyPart;return out;
}
void* __attribute__((thiscall)) Ctor(void* p,int kind,unsigned attacker){
    assert(kind==8&&attacker==1);auto& packet=*static_cast<Packet*>(p);packet={};packet.kind=kind;packet.attacker=attacker;
    packet.coli=Ptr(&packet.inlineColi);return p;
}
void __attribute__((thiscall)) Damage(void* p,void* info){
    auto& packet=*static_cast<Packet*>(info);assert(p==actor&&packet.kind==8&&packet.weapon==(punching?0u:2u)&&packet.attacker==1);
    assert(packet.coli==Ptr(&packet.inlineColi)&&packet.inlineColi.ref==3&&packet.damage>=0);
    if(punching){assert(packet.weapon==0&&packet.attacker==1&&actor[0x5E2]==1);++hitNotifications;}
    assert(std::fabs(packet.inlineColi.delta[0]-1)<.001f);
    unsigned flags=0;const auto before=bodyPart;
    const auto animation=CompactReaction(p,&bodyPart,false,&flags);
    assert(bodyPart==before);
    if(reactionScope.actor==Ptr(p))assert(flags==1&&animation==reinterpret_cast<const char*>(executable+((before&0xFF00)?0x38F1B4:0x38F1A4)));
    else assert(flags==0x8001&&std::strcmp(animation,"original")==0);
    flags=0;Read(Ptr(playerGeom)+0x3C,flags);assert(flags&2);Read(Ptr(weaponGeom)+0x3C,flags);assert(flags&2);
    float health=0;Read(Ptr(actor)+0x928,health);Put(actor,0x928,health-packet.damage);++damageCalls;
}
bool __attribute__((thiscall)) Wake(void* p,bool a,bool b,bool c){assert(p==actor&&a&&b&&!c);return true;}
void __attribute__((thiscall)) Impulse(void* p,const float* point,float power,const float* direction){
    assert(p==solver&&point[0]==5&&direction[0]==1&&direction[1]==0&&power>0&&power<=.045f);++impulses;}
void __attribute__((thiscall)) Effect(void* p,const float* point,const float* direction,int kind){
    assert(p==actor&&point[0]==5&&direction[0]==1&&kind==3);++effects;}
unsigned __attribute__((thiscall)) NativeElectricalSound(void* sound,void* owner,unsigned index,float* forward,float* position){
    assert(sound==nativeSound&&!owner&&index==32&&forward[2]==1&&position[0]==0);
    nativeVoiceAlive=true;Put(nativeVoice,0x7C,123u);Put(nativeVoice,0xAC,index);Put(nativeVoice,0x124,5u);
    ++nativeSoundPlays;return 123;
}
void* __attribute__((thiscall)) NativeSoundLookup(void* sound,unsigned ref){
    assert(sound==nativeSound&&ref==123);++nativeSoundLookups;return nativeVoiceAlive?nativeVoice:nullptr;
}
}
int main(){
    auto* exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x500000,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));assert(exe);
    executable=Ptr(exe);scale=100;thread=GetCurrentThreadId();originalReaction=OriginalReaction;
    Put(exe,0x42083C,Ptr(data));Put(data,0xA40,Ptr(player));Put(exe,0x420820,Ptr(sys));Put(sys,0xB8,Ptr(engine));Put(engine,0x90,Ptr(root));
    Put(root,0,Ptr(rootTable));Put(rootTable,0x264,executable+0xFD330);
    Put(actor,0,Ptr(actorTable));Put(actorTable,0x250,executable+0x116520);Put(actorTable,0x328,executable+0x10CE30);
    actor[0x5E2]=1;Put(actor,0x928,100.f);Put(actor,0x6C,Ptr(model));Put(actor,0x84,Ptr(model));Put(model,0x1FC,20u);Put(model,0x294,Ptr(model));
    Put(player,4,Ptr(playerGeom));Put(weapon,4,Ptr(weaponGeom));Put(playerGeom,0x3C,6u);Put(weaponGeom,0x3C,2u);
    Put(player,0x3A8,2u);Put(weapon,0x58,1u);
    api.resolve=Lookup;api.collision=Collision;api.flags=Flags;api.part=Part;api.ctor=Ctor;api.damage=Damage;api.itemType=ThrownType;
    api.wake=Wake;api.impulse=Impulse;api.effect=Effect;Put(actor,0x924,999.f);
    InteractionGame::Context context{};context.player=Ptr(player);context.playerRef=1;auto& item=context.hand[1];
    item.object=Ptr(weapon);item.ref=2;item.type=0x2A;item.valid=true;
    context.headWorld.position[0]=context.wristWorld[1].position[0]=-50;
    Stats output{};Native native;native.context=&context;native.root=Ptr(root);native.out=&output;
    native.mapping[0]=native.mapping[4]=native.mapping[8]=1;
    assert(native.Live()&&native.Owned(1,2)&&!native.Owned(2,2));
    auto contact=native.Cast(1,{0,0,0},{.1f,0,0});assert(contact.hit&&contact.actor==3&&contact.region==L::Region::Head);
    assert(castCalls==1&&flagCalls==4&&output.casts==1);
    L::Impact impact{1,2,0x2A,contact,{3,0,0},3,15};assert(native.Apply(impact)&&damageCalls==1&&output.healthBefore==100&&output.healthAfter==85);
    assert(output.lastActor==3&&output.lastType==0x2A);
    assert(output.compactReactions==1&&!reactionScope.actor);
    unsigned reactionFlags=0;assert(std::strcmp(CompactReaction(actor,&bodyPart,false,&reactionFlags),"original")==0&&reactionFlags==0x8001);
    occluded=true;assert(!native.Apply(impact)&&damageCalls==1);occluded=false;
    alive=false;assert(!native.Apply(impact));alive=true;
    actor[0x5E2]=0;assert(!native.Apply(impact));
    Put(actorTable,0x300,executable+0x237AC0);Put(model,0x308,Ptr(ragdoll));Put(ragdoll,0,Ptr(ragdollTable));
    Put(ragdollTable,0,executable+0x172410);Put(ragdoll,0x238,Ptr(actor));Put(ragdoll,0x148,Ptr(solver));ragdoll[0x21B]=1;
    Put(solver,4,Ptr(model));Put(solver,0x10,16u);
    Put(actor,0x928,-5.f);assert(native.Apply(impact)&&impulses==1&&effects==1&&damageCalls==1&&output.corpseHits==1);
    assert(output.healthBefore==-5&&output.healthAfter==-5&&actor[0x5E2]==0&&output.audioPlayed==2);
    assert(output.lastCorpseImpulse<=.045f);
    Put(actor,0x91C,9u);assert(!native.Apply(impact)&&impulses==1);Put(actor,0x91C,0u);
    Put(ragdoll,0x238,Ptr(player));assert(!native.Apply(impact)&&impulses==1);Put(ragdoll,0x238,Ptr(actor));
    actor[0x5E2]=1;Put(actor,0x928,85.f);
    Put(weapon,0x58,99u);assert(!native.Apply(impact));Put(weapon,0x58,1u);
    engine[0xBC]=1;assert(!native.Apply(impact));engine[0xBC]=0;
    Put(rootTable,0x264,executable+0xFD331);assert(!native.Live());Put(rootTable,0x264,executable+0xFD330);
    wall=true;assert(!native.Cast(1,{0,0,0},{.1f,0,0}).actor);wall=false;
    bodyPart=0x105;assert(native.Cast(1,{0,0,0},{.1f,0,0}).region==L::Region::Arm);
    // Exact mesh bounds and transformed shape, rather than the inflated item sphere.
    Put(exe,0x4BA0C0,Ptr(poolTop));Put(poolTop,0xC,Ptr(pool));Put(pool,0xC,Ptr(child));
    Put(weapon,0x3C,Ptr(child));Put(child,0x68,17u);Put(exe,0x4C3E08+17*4,Ptr(primitive));Put(primitive,2,static_cast<unsigned short>(7));
    const float basis[9]{0,0,1,0,1,0,1,0,0},low[3]{-1,-2,-3},high[3]{1,2,37};
    Put(child,0,basis);Put(primitive,0x20,low);Put(primitive,0x2C,high);
    L::V centre{},half{};InteractionGame::Transform pose{};
    assert(Mesh(Ptr(weapon),pose,centre,half)&&std::fabs(half.z-.2f)<.0001f&&std::fabs(half.x-.01f)<.0001f);
    item.world.valid=context.wristWorld[1].valid=true;std::memcpy(item.world.basis,basis,sizeof(basis));context.wristWorld[1].position[0]=0;
    HandsMath::Transform render{};std::memcpy(render.rotation,basis,sizeof(basis));
    Hands::Hand hand{};hand.pose.tick=100;L::Hand shape{};assert(Shape(context,1,hand,native.mapping,render,{},shape)&&shape.count);
    for(unsigned i=0;i<shape.count;++i)assert(shape.world[i].z>0&&shape.world[i].z<.386f&&std::fabs(shape.world[i].x)<=.026f);
    // A held native root can remain frozen while the rendered weapon moves.
    const auto previous=shape;render.position[0]=35;context.wristWorld[1].position[0]=35;
    hand.pose.position[0]=.35f;assert(Shape(context,1,hand,native.mapping,render,{},shape));
    for(unsigned i=0;i<shape.count;++i){assert(std::fabs(shape.world[i].x-previous.world[i].x-.35f)<.0001f);
        assert(std::fabs(shape.tracking[i].x-previous.tracking[i].x-.35f)<.0001f);}
    assert(item.world.position[0]==0); // Regression: the old source never moves.
    const float gunLow[3]{-4,-12,-25},gunHigh[3]{4,12,85};
    Put(primitive,0x20,gunLow);Put(primitive,0x2C,gunHigh);
    context.wristWorld[1].position[1]=-28;
    auto& gunWrist=context.wristWorld[1];
    std::memcpy(gunWrist.basis,basis,sizeof(basis));
    auto captureWrist=render;
    captureWrist.position[1]=-28;
    // Shotgun, M4, MP5, MP7, MP9, TMP and TRG all use the full firearm bounds.
    for(int type:{7,6,5,34,35,36,31}){
        item.type=type;
        assert(Shape(context,1,hand,native.mapping,render,captureWrist,shape)&&shape.count==L::MaxPoints);
        assert(shape.world[0].z<-.24f&&shape.world[L::MaxPoints-5].z>.84f);
    }
    // The draw cache stays on the first frame during a straight thrust.
    // Only the muzzle reaches the target before the next draw arrives.
    struct Target final:L::Adapter {
        float plane=0;
        L::Contact Cast(unsigned,L::V from,L::V to)override{
            if(from.z>=plane||to.z<plane)return {};
            const float fraction=(plane-from.z)/(to.z-from.z);
            return {true,fraction,3,0,L::Region::Torso,from+(to-from)*fraction};
        }
        bool Apply(const L::Impact& impact)override{return impact.velocity.z>0;}
    } target;
    const float muzzleDepth=shape.world[L::MaxPoints-5].z;
    target.plane=muzzleDepth+.07f;
    L::Engine melee;L::Frame stroke;stroke.player=1;stroke.allowed=true;
    const auto step=[&](float depth){
        gunWrist.position[2]=depth*scale;hand.pose.position[2]=depth;hand.pose.tick+=20;
        stroke.tick=hand.pose.tick;++stroke.gameFrame;
        auto& sample=stroke.hands[1];
        assert(Shape(context,1,hand,native.mapping,render,captureWrist,sample));
        sample.wrist=sample.wristFromHead={.35f,-.28f,depth};
        sample.gripping=true;
        assert(std::fabs(sample.world[L::MaxPoints-5].z-muzzleDepth-depth)<.001f);
        return melee.Tick(stroke,target);
    };
    assert(!step(0).hits&&!step(.045f).hits&&step(.09f).hits==1&&!step(.04f).hits);
    Put(primitive,2,static_cast<unsigned short>(12));assert(!Shape(context,1,hand,native.mapping,render,captureWrist,shape));
    gunWrist.position[2]=0;
    context.wristWorld[1].position[1]=0;
    item.type=ItemPolicy::StunGun;context.wristWorld[1].position[0]=0;native.used=0;
    const auto electrical=native.Cast(1,{0,0,0},{.1f,0,0});const auto beforeStun=damageCalls;
    assert(native.Stun(1,electrical)&&damageCalls==beforeStun+1); // Same stock weapon REF/HITINFO receiver.
    item.type=0x2A;assert(!native.Stun(1,electrical));item.type=ItemPolicy::StunGun;
    occluded=true;assert(!native.Stun(1,electrical));occluded=false;
    actor[0x5E2]=0;assert(!native.Stun(1,electrical));actor[0x5E2]=1;
    Put(weapon,0x58,99u);assert(!native.Stun(1,electrical));
    // Play an actual electrical set from this scene's sound bank. The numeric
    // index is an offset discovered by validated name, never a hardcoded ID.
    Put(weapon,0x58,1u);Put(sys,0xB0C,Ptr(nativeSound));Put(nativeSound,0,executable+0x340000);
    Put(exe,0x340118,executable+0xC5E10);Put(exe,0x340120,executable+0xC9BF0);Put(exe,0x340058,executable+0xC8060);
    Put(nativeSound,0x522C,Ptr(nativeBank));Put(nativeSound,0x5230,unsigned(sizeof(nativeBank)));
    const auto key="audio:animations/resources/alllevels/hero/1_person/ub_stab_cc_stungun_01/ub_stab_cc_stungun_01_00#set";
    std::memcpy(nativeBank+300,key,std::strlen(key)+1);Put(nativeBank,32,2u);Put(nativeBank,40,300u);
    Put(nativeBank,52,80u);Put(nativeBank,56,0x00010001u);Put(nativeBank,80,100u);
    Put(nativeBank,100,1u);Put(nativeBank,120,160u);Put(nativeBank,160,4u);
    exe[0xC5E10]=0xE9;Put(exe,0xC5E11,std::uint32_t(Ptr(reinterpret_cast<void*>(&NativeElectricalSound))-(executable+0xC5E15)));
    exe[0xC9BF0]=0xE9;Put(exe,0xC9BF1,std::uint32_t(Ptr(reinterpret_cast<void*>(&NativeSoundLookup))-(executable+0xC9BF5)));
    nativeStunAudioKnown=true;assert(PlayStun(native,1,500)&&nativeSoundPlays==1&&stunVoice[1].tick==500);
    assert(stunVoice[1].voice==123&&output.audioPlayed==3);
    // A continuously held attack repeats after native completion, including in
    // the air without any victim impact. Pending/playing voices never overlap.
    TickStunSound(native,1,true,550);assert(!nativeSoundLookups&&nativeSoundPlays==1);
    TickStunSound(native,1,true,600);assert(nativeSoundLookups==1&&nativeSoundPlays==1);
    Put(nativeVoice,0x124,1u);TickStunSound(native,1,true,800);assert(nativeSoundPlays==1);
    Put(nativeVoice,0x124,4u);Put(nativeVoice,0x84,0x4000u);
    TickStunSound(native,1,true,900);assert(nativeSoundPlays==1); // Native play flag also blocks a transitional state.
    Put(nativeVoice,0x84,0u);TickStunSound(native,1,true,1000);assert(nativeSoundPlays==2&&stunVoice[1].tick==1000);
    nativeVoiceAlive=false;TickStunSound(native,1,false,1200);assert(nativeSoundPlays==2);
    // Repressing after the finite native voice is gone may start a fresh one.
    TickStunSound(native,1,true,1200);assert(nativeSoundPlays==3);
    Put(nativeVoice,0x124,2u);TickStunSound(native,1,true,1400);assert(nativeSoundPlays==3); // Suspended, not finished.
    Put(nativeVoice,0x124,12u);TickStunSound(native,1,true,1600);assert(nativeSoundPlays==4);
    Put(nativeVoice,0xAC,999u);TickStunSound(native,1,true,1800);assert(nativeSoundPlays==4); // Foreign/reused receipt.
    Put(nativeVoice,0xAC,32u);Put(nativeVoice,0x7C,124u);TickStunSound(native,1,true,2000);assert(nativeSoundPlays==4);
    Put(nativeVoice,0x7C,123u);Put(nativeVoice,0x124,99u);TickStunSound(native,1,true,2200);assert(nativeSoundPlays==4);
    Put(nativeVoice,0x124,4u);
    engine[0xBC]=1;assert(!PlayStun(native,1,2400)&&nativeSoundPlays==4);engine[0xBC]=0;
    Put(weapon,0x58,99u);assert(!PlayStun(native,1,2400)&&nativeSoundPlays==4);Put(weapon,0x58,1u);
    Put(exe,0x340120,executable+0xC9BF1);assert(!PlayStun(native,1,2400)&&nativeSoundPlays==4);
    Put(exe,0x340120,executable+0xC9BF0);
    Put(exe,0x340118,executable+0xC5E11);assert(!PlayStun(native,1,2600)&&nativeSoundPlays==4);
    // A packaged original crackle has priority even when the scene bank lacks
    // that animation node. Playing/inactive PCM frames never layer native cues.
    MeleeAudio::pcmAsset=MeleeAudio::pcmStarts=true;const auto audioBefore=output.audioPlayed;
    TickStunSound(native,1,true,2800);assert(MeleeAudio::lastStunActive&&nativeSoundPlays==4&&output.audioPlayed==audioBefore+1);
    MeleeAudio::pcmStarts=false;TickStunSound(native,1,true,3000);assert(nativeSoundPlays==4&&output.audioPlayed==audioBefore+1);
    TickStunSound(native,1,false,3100);assert(!MeleeAudio::lastStunActive&&nativeSoundPlays==4);
    engine[0xBC]=1;TickStunSound(native,1,true,3200);assert(!MeleeAudio::lastStunActive);engine[0xBC]=0;
    Put(weapon,0x58,99u);TickStunSound(native,1,true,3300);assert(!MeleeAudio::lastStunActive);Put(weapon,0x58,1u);
    item.type=0x2A;TickStunSound(native,1,true,3400);assert(!MeleeAudio::lastStunActive);item.type=ItemPolicy::StunGun;
    MeleeAudio::pcmAsset=false;
    // Body contacts have native hurt/AI events and small bounded damage;
    // deliberate head contacts incapacitate immediately without HP loss.
    punching=true;item={};Put(player,0x3A8,0u);bodyPart=1;Put(actor,0x928,100.f);actor[0x5E2]=1;
    unsigned char jump[]{0xE9,0,0,0,0};const unsigned relative=unsigned(Ptr(reinterpret_cast<void*>(&Knockout))-(executable+0x103210)-5);
    std::memcpy(jump+1,&relative,4);std::memcpy(exe+0x103210,jump,5);Put(actorTable,0x5FC,executable+0x103210);
    Put(actorTable,0x120,executable+0xE7770);api.message=KnockoutEvent;context.sceneGeneration=1;
    api.animation=Animation;Put(actorTable,0x1F4,executable+0x102A80);
    const unsigned animationRelative=unsigned(Ptr(reinterpret_cast<void*>(&PlayAnimation))-(executable+0x102A80)-5);
    std::memcpy(jump+1,&animationRelative,4);std::memcpy(exe+0x102A80,jump,5);
    contact=native.Cast(1,{0,0,0},{.1f,0,0});assert(contact.actor==3);
    L::Impact fist{1,L::FistRef(1),L::FistType,contact,{3,0,0},3,10};
    for(const float hp:{.25f,1.f,3.f,100.f}){
        ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,hp);
        const auto before=knockouts,hitsBefore=hitNotifications,posesBefore=flinches;
        for(unsigned i=0;i<4;++i){
            assert(native.Apply(fist));const float expected=hp<=1?hp:std::max(1.f,hp-1.3f*(i+1));
            assert(std::fabs(output.healthAfter-expected)<.001f&&knockouts==before+(i==3));
        }
        const float remaining=output.healthAfter;
        assert(actor[0x5E2]==2&&hitNotifications==hitsBefore+4&&flinches==posesBefore+3);
        assert(native.Apply(fist)&&output.healthAfter==remaining&&hitNotifications==hitsBefore+4);
        actor[0x5E2]=3;assert(native.Apply(fist)&&output.healthAfter==remaining&&hitNotifications==hitsBefore+4);
    }
    ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);bodyPart=0x101;
    const auto firstPunch=faceAnimations;
    assert(native.Apply(fist)&&faceAnimations==firstPunch+1);
    assert(native.Apply(fist)&&faceAnimations==firstPunch+1);
    fist.contact.region=L::Region::Head;bodyPart=2;
    for(const float hp:{.25f,1.f,3.f,100.f}){
        ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,hp);const auto before=knockouts,posesBefore=flinches;
        assert(native.Apply(fist)&&knockouts==before+1&&actor[0x5E2]==2&&output.healthAfter==hp&&flinches==posesBefore);
    }
    punchKnockout=false;actor[0x5E2]=1;Put(actor,0x928,3.f);const auto beforeDisabled=knockouts;
    assert(native.Apply(fist)&&knockouts==beforeDisabled&&actor[0x5E2]==1&&output.healthAfter==3);punchKnockout=true;
    Put(actorTable,0x120,executable+0xE7771);assert(!native.Apply(fist));Put(actorTable,0x120,executable+0xE7770);
    Put(player,0x3A8,2u);assert(!native.Apply(fist));
    item.object=Ptr(weapon);item.ref=2;item.type=6;item.valid=true;Put(weapon,0x58,1u);Put(player,0x3A8,2u);bodyPart=1;
    contact=native.Cast(1,{0,0,0},{.1f,0,0});L::Impact butt{1,2,6,contact,{3,0,0},3,25};
    for(const float hp:{.25f,1.f,3.f,100.f}){
        ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,hp);const auto before=knockouts;
        for(unsigned i=0;i<4;++i){assert(native.Apply(butt));const float expected=hp<=1?hp:std::max(1.f,hp-1.3f*(i+1));
            assert(std::fabs(output.healthAfter-expected)<.001f&&knockouts==before+(i==3));}
        const auto remaining=output.healthAfter;assert(native.Apply(butt)&&knockouts==before+1&&output.healthAfter==remaining);
    }
    auto headButt=butt;headButt.contact.region=L::Region::Head;++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);
    const auto beforeHeadButt=knockouts;bodyPart=2;
    assert(native.Apply(headButt)&&knockouts==beforeHeadButt+1&&output.healthAfter==100);

    // The player stands on the front side. A lateral swing can still report
    // the rear bit when its direction is passed to the stock hit classifier.
    const float oppositeAxes[]{-1,0,0,0,1,0,0,0,1};
    Put(actorWorld,0,oppositeAxes);Put(actor,4,Ptr(actorWorld));
    context.bodyWorld.valid=true;context.bodyWorld.position[0]=60;
    for(int type:{6,0x27}){
        ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);
        item.type=headButt.type=type;
        const auto before=faceAnimations,oldKnockouts=knockouts;
        assert(native.Apply(headButt)&&faceAnimations==before+1&&actor[0x5E2]==1&&output.healthAfter==100);
        assert(native.Apply(headButt)&&knockouts==oldKnockouts+1&&actor[0x5E2]==2&&faceAnimations==before+1);
    }
    ++context.sceneGeneration;actor[0x5E2]=1;item.type=6;
    context.bodyWorld.position[0]=-60;bodyPart=0x103;
    assert(native.Apply(butt)); // Body meter remains independent of impact angle.
    headButt.type=6;
    const auto rear=knockouts;
    assert(native.Apply(headButt)&&knockouts==rear+1&&actor[0x5E2]==2);
    context.bodyWorld.valid=false;Put(actor,4,std::uintptr_t(0));bodyPart=1;
    // Script-driven KO can complete after the event. No repeated hit/KO
    // notifications while pending, no fallback after native completion.
    deferKnockout=true;++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,.25f);
    for(unsigned i=0;i<4;++i)assert(native.Apply(butt));
    const auto pendingEvents=knockoutEvents,pendingHits=hitNotifications,pendingKnockouts=knockouts;
    const auto fallbackBefore=output.stunKnockoutFallbacks;
    assert(output.stunPending==1&&!native.Apply(butt)&&knockoutEvents==pendingEvents&&hitNotifications==pendingHits);
    actor[0x5E2]=2;native.ObserveStun(stunClock.Now()+5000);
    assert(!output.stunPending&&output.stunKnockoutFallbacks==fallbackBefore&&knockouts==pendingKnockouts);
    // An unanswered event has exactly one verified native state fallback at
    // three seconds; it never emits another event or changes HP/witness data.
    ++context.sceneGeneration;actor[0x5E2]=1;
    for(unsigned i=0;i<4;++i)assert(native.Apply(butt));
    const auto overdueEvents=knockoutEvents,overdueHits=hitNotifications;
    const auto after=stunClock.Now()+3001;native.ObserveStun(after);native.ObserveStun(after+5000);
    assert(actor[0x5E2]==2&&output.stunKnockoutFallbacks==fallbackBefore+1&&knockouts==pendingKnockouts+1);
    assert(!output.stunPending&&knockoutEvents==overdueEvents&&hitNotifications==overdueHits);
    float keptHp=0;assert(Read(Ptr(actor)+0x928,keptHp)&&keptHp==.25f);
    deferKnockout=false;
    const auto bluntKnockouts=knockouts;
    // Blade contacts retain the lethal native damage path.
    item.type=0x2A;punching=false;actor[0x5E2]=1;Put(actor,0x928,1.f);
    const auto bladeDamageBefore=damageCalls;
    assert(native.Apply(impact)&&damageCalls==bladeDamageBefore+1&&output.healthAfter<0&&knockouts==bluntKnockouts);
    punching=true;
    installed=enabled=true;assert(!Handles(6));
    item={};
    // All non-blade thrown objects share the same head/body policy.
    Put(player,0x3A8,0u);Put(weapon,0x58,0u);Put(weapon,0x4C,1u);bodyPart=1;
    installed=true;context.gameplay=context.supported=true;context.busy=false;context.gameThread=GetCurrentThreadId();
    const float start[]{0,0,0},end[]{10,0,0};Put(actor,0x928,10.f);actor[0x5E2]=1;++context.sceneGeneration;
    const auto damageBefore=Snapshot().hits;
    assert(!TestThrow(context,2,Ptr(weapon),false,start,end,5.f)&&Snapshot().hits==damageBefore);thrownHitsEnabled=true;
    Put(player,0x1050,Ptr(actor));Put(actorTable,0x120,executable+0xE7770);actor[0x9D9]=4;
    assert(!TestThrow(context,2,Ptr(weapon),false,start,end,5.f)&&Snapshot().hits==damageBefore);
    Put(player,0x1050,std::uintptr_t(0));actor[0x9D9]=0;
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,5.f)&&actor[0x5E2]==1&&std::fabs(Snapshot().healthAfter-7.4f)<.001f);
    Put(weapon,0x58,1u);assert(!TestThrow(context,2,Ptr(weapon),false,start,end,5.f));Put(weapon,0x58,0u);
    engine[0xBC]=1;assert(!TestThrow(context,2,Ptr(weapon),true,start,end,5.f));engine[0xBC]=0;
    assert(!TestThrow(context,2,Ptr(weapon),true,start,end,.5f));
    for(const float hp:{.25f,100.f}){
        ++context.sceneGeneration;bodyPart=2;actor[0x5E2]=1;Put(actor,0x928,hp);const auto before=knockouts,posesBefore=flinches;
        assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&actor[0x5E2]==2&&knockouts==before+1&&Snapshot().healthAfter==hp);
        assert(flinches==posesBefore&&!TestThrow(context,2,Ptr(weapon),false,start,end,3.f));
    }
    ++context.sceneGeneration;bodyPart=1;actor[0x5E2]=1;Put(actor,0x928,.25f);const auto throwFlinches=flinches;
    for(unsigned i=0;i<3;++i)assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&Snapshot().healthAfter==.25f);
    assert(actor[0x5E2]==1&&flinches==throwFlinches+3);
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&actor[0x5E2]==2&&Snapshot().healthAfter==.25f);
    assert(flinches==throwFlinches+3);actor[0x5E2]=1;
    // Coin is entirely outside custom hit handling. Even repeated head/body
    // crossings must not trace, damage, animate, stun, play impact audio or
    // fabricate an assault. Its native physics and distraction run elsewhere.
    ++context.sceneGeneration;Put(actor,0x928,100.f);Put(weapon,0x50,5u);
    // Deliberately disagree with the weapon-only template field. A real coin
    // has a different native class and must use the game's type dispatcher.
    thrownType=ItemPolicy::Coin;Put(gunTemplate,0x160,6);
    const auto coinKnockouts=knockouts,coinPoses=flinches,coinDamageCalls=damageCalls,coinCasts=castCalls;
    const auto beforeCoin=Snapshot();
    const auto typeQueries=thrownTypeQueries,coinAccusations=NativeKnifeThrow::dispatchedAssaults;
    for(unsigned i=0;i<12;++i){bodyPart=i%2?1:2;assert(!TestThrow(context,2,Ptr(weapon),false,start,end,9.f));}
    float coinHealth=0;Read(Ptr(actor)+0x928,coinHealth);
    assert(knockouts==coinKnockouts&&flinches==coinPoses&&damageCalls==coinDamageCalls&&castCalls==coinCasts&&coinHealth==100&&actor[0x5E2]==1);
    assert(Snapshot().hits==beforeCoin.hits&&Snapshot().stunHits==beforeCoin.stunHits&&Snapshot().audioPlayed==beforeCoin.audioPlayed);
    assert(thrownTypeQueries==typeQueries+12&&NativeKnifeThrow::dispatchedAssaults==coinAccusations);
    for(const int card:{0x91,0xEC,0xF6,0x12F}){
        thrownType=card;bodyPart=0x103;
        assert(!TestThrow(context,2,Ptr(weapon),false,start,end,7.f));
        assert(damageCalls==coinDamageCalls&&castCalls==coinCasts&&knockouts==coinKnockouts);
    }
    thrownType=6;Put(gunTemplate,0x160,ItemPolicy::Coin);bodyPart=1;
    for(unsigned i=0;i<3;++i)assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&actor[0x5E2]==1);
    thrownType=ItemPolicy::Coin;Put(gunTemplate,0x160,6);bodyPart=2;
    for(unsigned i=0;i<5;++i)assert(!TestThrow(context,2,Ptr(weapon),false,start,end,9.f)&&actor[0x5E2]==1);
    assert(knockouts==coinKnockouts);
    thrownType=6;Put(gunTemplate,0x160,ItemPolicy::Coin);bodyPart=1;
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&actor[0x5E2]==2&&knockouts==coinKnockouts+1);
    ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);
    missingDirectional=true;const auto fallbackPoses=flinches;
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&flinches==fallbackPoses+1&&actor[0x5E2]==1);
    missingDirectional=false;rejectAnimation=true;const auto failures=Snapshot().flinchFailures;
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,3.f)&&Snapshot().flinchFailures==failures+1&&flinches==fallbackPoses+1);rejectAnimation=false;
    ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);muzzleOnly=true;
    const FlightShape longGun{{{0,0,-.2f},{0,0,.8f}},true};
    assert(!TestThrow(context,2,Ptr(weapon),false,start,end,5.f));
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,5.f,longGun));
    wall=true;
    assert(!TestThrow(context,2,Ptr(weapon),false,start,end,5.f,longGun));
    wall=muzzleOnly=false;
    ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);trayEdgeOnly=true;
    const FlightShape tray{{{0,-.19f,0},{0,.19f,0}},true,{{0,0,.20f},{0,0,0}}};
    thrownType=0xD8;bodyPart=0x103;
    const auto faces=faceAnimations,playsBeforeFace=flinches;
    facePainCue=executable+0x402CB4;Put(exe,0x402CB4,15u);Put(actor,0x20C,1u);Put(sys,0xB0C,Ptr(nativeSound));
    Put(actorTable,0x660,executable+0x237440);api.voiceSlot=FaceVoiceSlot;api.speaking=FaceSpeaking;api.speech=FaceSpeech;
    assert(!TestThrow(context,2,Ptr(weapon),false,start,end,5.f));
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,5.f,tray)&&actor[0x5E2]==1&&faceAnimations==faces+1&&flinches==playsBeforeFace+1);
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,5.f,tray)&&actor[0x5E2]==2&&faceVoiceStarts==1);
    ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);
    missingPacify=faceVoicePlaying=true;
    const auto fallbackFace=faceFallbacks;
    assert(TestThrow(context,2,Ptr(weapon),false,start,end,5.f,tray)&&actor[0x5E2]==1&&faceFallbacks==fallbackFace+1&&faceVoiceStarts==1);
    missingPacify=faceVoicePlaying=false;
    const auto modelAt=Ptr(model);
    auto& visual=faceReactions[0];
    visual.actor={3,Ptr(actor),modelAt};visual.started=GetTickCount()-480;
    CaptiveAnimation::Overlay overlay{};
    assert(FaceReactionPose(modelAt,overlay)&&overlay.from==&visual.keys[2]&&overlay.to==&visual.keys[3]&&overlay.weight==1);
    assert(!FaceReactionPose(modelAt+4,overlay));
    actor[0x5E2]=2;
    assert(!FaceReactionPose(modelAt,overlay)&&!visual.actor.ref);
    actor[0x5E2]=1;
    visual.actor={3,Ptr(actor),modelAt};visual.started=GetTickCount()-1600;
    assert(!FaceReactionPose(modelAt,overlay)&&!visual.actor.ref);
    for(const int prop:{0x7C,0x111,0x71,0xE7,0xD9}){
        ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);
        thrownType=prop;bodyPart=1;
        assert(TestThrow(context,2,Ptr(weapon),false,start,end,1.25f,tray)&&actor[0x5E2]==1);
    }
    trayEdgeOnly=false;
    for(const auto type:{0xD9,0x27,0xCA}){
        ++context.sceneGeneration;actor[0x5E2]=1;Put(actor,0x928,100.f);
        thrownType=type;bodyPart=type==0xD9?2:0x103;
        assert(TestThrow(context,2,Ptr(weapon),false,start,end,5.f)&&actor[0x5E2]==2);
    }
    thrownHitsEnabled=false;actor[0x5E2]=1;
    assert(NativeKnifeThrow::dispatchedAssaults>0&&Snapshot().assaultSignals>0);
    disarmEnabled=gunContact=true;api.ref=Reference;Put(weapon,0x58,3u);Put(weapon,0x50,5u);Put(gunTemplate,0x160,6);
    Put(actor,0x3A8,2u);Put(actor,0x928,10.f);Put(actorTable,0x4C4,executable+0x105000);
    const auto jumpTo=[&](unsigned rva,void* fn){unsigned char bytes[]{0xE9,0,0,0,0};const unsigned relative=unsigned(Ptr(fn)-(executable+rva)-5);
        std::memcpy(bytes+1,&relative,4);std::memcpy(exe+rva,bytes,5);};
    jumpTo(0x105000,reinterpret_cast<void*>(&Gun));jumpTo(0x23C8B0,reinterpret_cast<void*>(&DisarmNative));
    context.wristWorld[1].valid=true;context.wristWorld[1].position[0]=0;
    context.wristWorld[1].basis[0]=context.wristWorld[1].basis[4]=context.wristWorld[1].basis[8]=1;
    bool grips[2]{},available[2]{false,true};assert(!Disarm(context,true,grips,available));
    grips[1]=true;assert(Disarm(context,true,grips,available)==2&&disarmCalls==1&&InteractionGame::disarmPickups==1);
    assert(!Disarm(context,true,grips,available)&&disarmCalls==1); // Holding does not repeat the disarm.
    grips[1]=false;Disarm(context,false,grips,available);grips[1]=true;
    available[1]=false;assert(!Disarm(context,true,grips,available)&&disarmCalls==1);
    VirtualFree(exe,0,MEM_RELEASE);
    std::puts("Physical melee native: COLI/HITINFO x86 ABI, exact refs, original damage receiver, collision guards, mesh shapes, held electrical voice lifecycle PASS");
}
