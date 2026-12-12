#include "native_hostage.cpp"
#include <cassert>
namespace NativeElevator {bool Enabled(){return false;}void UpdateActor(void* object,ActorUpdate original){original(object);}}
using namespace NativeHostage;
namespace {
unsigned char hero[0x1500]{},actor[0xB60]{},model[0x300]{},bones[0x90]{},lookup[32]{},geometry[0x70]{};
unsigned char gameData[0xA50]{},sys[0xC0]{},manager[0xC0]{},root[8]{},header[0x38]{};
unsigned char heroGeometry[0x70]{},group[8]{},parentGeometry[0x70]{},boid[0xF0]{},locator[0x30]{},navigation[8]{};
bool pairSelfHit=false,pairPersistentSelf=false;
bool wall=false,sideWall=false,turnWall=false,forwardWall=false,ground=true,ledge=false,navigationAccepts=true,navigationFlag=false;float navigationFloorSnap=0,navigationSideSnap=0,groundHeight=-10,groundSlopeX=0,groundSlopeZ=0,pairDoor=0;
bool floorProp=false;unsigned placements=0,teleports=0;
unsigned begins=0,ends=0,paths=0,stops=0,animStops=0,observed=0;bool alive=true;bool delayedStun=false;
unsigned disarms=0;
unsigned actorFrames=0,reactions=0,processedReactions=0;bool reactionPending=false;float pendingDamage=0;
unsigned stateCalls=0,damageCalls=0;bool animationRootMotion=false;
template<class T> void Put(void* p,unsigned off,const T& value){std::memcpy(static_cast<unsigned char*>(p)+off,&value,sizeof(value));}
std::uintptr_t Ptr(void* p){return reinterpret_cast<std::uintptr_t>(p);}
std::uintptr_t __cdecl Resolve(unsigned ref){return ref==72?Ptr(hero):ref==71&&alive?Ptr(actor):0;}
unsigned __thiscall Ref(void* a){assert(a==actor||a==hero);return a==hero?72:71;}
void __thiscall Invert(float* delta){for(unsigned i=0;i<3;++i)delta[i]=-delta[i];}
void __thiscall NativeProjectile(void*,void* packet){
    auto* shot=reinterpret_cast<Coli*>(static_cast<std::uintptr_t*>(packet)[0]);
    ProjectileDirection(shot->delta,projectileNegateReturn);
}
void __thiscall Message(void* object,unsigned id,void* packet,void* source){
    if(id==0x91F){assert(object==actor&&packet&&!source);
        const auto& event=*static_cast<ThrowWitnessLogic::Perception*>(packet);
        assert(event.subject==72&&event.kind==1&&event.priority==4&&event.reason==7);
        ++reactions;reactionPending=true;return;}

    if(id==0x921||id==0x923||id==0xA120){
        std::uintptr_t shield=99;unsigned char bits=4;
        assert(ReadMemory(Ptr(hero)+0x1050,shield)&&!shield);
        assert(ReadMemory(Ptr(actor)+0x9D9,bits)&&!(bits&4));
    }
    if(id==0x924)++begins;if(id==0x92D||id==0x92E){++ends;delayedStun=true;}++observed;
}
void __thiscall ActorUpdate(void* object){++actorFrames;
    if(object!=actor)return;
    // Real damage can be deferred until the NPC frame. An immediate HP mock
    // missed the previous bug, which skipped the entire native pipeline.
    if(pendingDamage){float hp=0;assert(ReadMemory(Ptr(actor)+0x928,hp));hp-=pendingDamage;pendingDamage=0;
        Put(actor,0x928,hp);if(hp<=0)actor[0x5E2]=0;}
    if(delayedStun){delayedStun=false;actor[0x5E2]=2;}
    if(animationRootMotion){float point[3]{};
        ReadMemory(Ptr(parentGeometry)+0x24,point);point[0]+=25;Put(parentGeometry,0x24,point);
        ReadMemory(Ptr(boid)+0x1C,point);point[0]+=25;Put(boid,0x1C,point);}
    if(reactionPending){reactionPending=false;++processedReactions;}
}
void __thiscall Disarm(void* a){assert(a==actor);++disarms;}
int __thiscall State(void* a,unsigned state){++stateCalls;if(a==actor)actor[0x5E2]=static_cast<unsigned char>(state);return static_cast<int>(state);}
float __thiscall Damage(void* a,float amount){++damageCalls;if(a!=actor)return 50;float hp=0;assert(ReadMemory(Ptr(actor)+0x928,hp));hp-=amount;Put(actor,0x928,hp);return hp;}
void __thiscall PathEnable(void* a,bool active){assert(a==actor);actor[0x8D8]=(actor[0x8D8]&0x7F)|(active?0x80:0);}
void __thiscall BoidSpeed(void* a,float value){assert(a==actor);Put(boid,0x34,value);}
void __thiscall Place(void* a,const float* basis,const float* position){
    assert(a==actor||a==hero);
    auto* geometry=a==actor?parentGeometry:heroGeometry;
    Put(geometry,0,*reinterpret_cast<const float(*)[9]>(basis));Put(geometry,0x24,*reinterpret_cast<const float(*)[3]>(position));
    if(a==actor)++placements;
}
bool __thiscall Teleport(void* b,const float* position){assert(b==boid);++teleports;
    if(pairPersistentSelf){unsigned mask=0;assert(ReadMemory(Ptr(geometry)+0x3C,mask)&&mask==2u);
        assert(ReadMemory(Ptr(heroGeometry)+0x3C,mask)&&mask==2u);}
    if(!navigationAccepts)return navigationFlag;
    float result[3]{position[0]+navigationSideSnap,position[1]+navigationFloorSnap,position[2]};
    Put(boid,0x1C,result);Put(boid,0x28,result);return navigationFlag;}
void NativeMovementUpdate(){float point[3]{};assert(ReadMemory(Ptr(boid)+0x1C,point));
    const auto root=Vector(point)*(1/scale)-lease.boidOffset;Store(root*scale,point);Put(parentGeometry,0x24,point);}
void __thiscall Stop(void* a,unsigned char,int,bool){assert(a==actor);++stops;}
bool __thiscall Collision(void*,Coli* hit,int,int mask,int,bool,bool){
    if(hit->delta[1]<=-134.99f&&hit->delta[0]==0&&hit->delta[2]==0){
        if(!ground||(ledge&&hit->origin[2]<-1.5f))return false;
        const float height=groundHeight+groundSlopeX*hit->origin[0]+groundSlopeZ*hit->origin[2]+
            (floorProp&&(mask&0x10)?25.f:0.f);
        hit->fraction=(hit->origin[1]-height)/(-hit->delta[1]);
        hit->point[0]=hit->origin[0];hit->point[1]=height;hit->point[2]=hit->origin[2];return true;
    }
    unsigned bits=0;ReadMemory(Ptr(geometry)+0x3C,bits);
    if(pairPersistentSelf&&(bits&2u)){hit->ref=71;hit->fraction=0;return true;}
    if(pairSelfHit){pairSelfHit=false;hit->ref=71;hit->fraction=0;return true;}
    if(pairDoor&&(mask&0x10)&&hit->delta[2]!=0){
        const float t=(pairDoor-hit->origin[2])/hit->delta[2];
        if(t>=0&&t<=1){
            hit->fraction=t;
            hit->point[2]=pairDoor;
            return true;
        }
    }
    if(wall||(sideWall&&std::fabs(hit->origin[0])>=22.9f)||
       (turnWall&&std::fabs(hit->delta[0])>.01f)||(forwardWall&&hit->delta[2]<-.01f)){
        hit->fraction=.1f;return true;
    }
    return false;
}
void __thiscall MovementFactor(void* object,float value){assert(object==actor);Put(actor,0x5B0,value);}
void __thiscall StopAll(void* object,bool finish){assert(object==actor&&!finish);++animStops;}
unsigned waitPoses=0;bool onlyReloadDown=false;
std::uintptr_t __thiscall FindSurrender(void* object,const char* name){
    assert(object==actor);
    if(std::strcmp(name,"/AI/Surrender_Crouch")==0)return onlyReloadDown?0:Ptr(header);
    assert(onlyReloadDown&&std::strcmp(name,"/Human_Shield/Reload_Down")==0);return Ptr(header);
}
void __thiscall BlendSurrender(void* object,void* clip,float frame,float weight,bool exact,unsigned flags){
    assert(object==actor&&clip==header&&frame>18.99f&&frame<19&&weight==1&&exact&&!flags);++waitPoses;}
void __thiscall Flags(void* object,unsigned add,unsigned remove){unsigned bits=0;
    assert(ReadMemory(Ptr(object)+0x3C,bits));Put(object,0x3C,(bits|add)&~remove);
}
unsigned directionCalls=0;float nativeMotionSpeed=2;
unsigned shieldReloadDownCalls=0;
void __thiscall OriginalShieldReloadDown(void*){++shieldReloadDownCalls;}
void __thiscall OriginalDirection(void*,const float*,const float*,float* movement,float* rotation){
    ++directionCalls;movement[0]=0;movement[1]=.25f;movement[2]=nativeMotionSpeed;rotation[0]=7;
}
unsigned char nativeManager[8]{},grabAction[0x20]{},freeAction[0x20]{};
unsigned nativeStarts=0,nativeCleanups=0,knockoutAnimations=0;bool deferEntry=false,deferRelease=false,releaseMovesVictim=false;
void __thiscall StartShield(void* h,void* victim){assert(h==hero&&victim==actor);++nativeStarts;
    Put(grabAction,0,executable+0x3923E0);Put(grabAction,4,NativeHostageAction::Grab);
    Put(grabAction,8,Ptr(actor));Put(grabAction,0x10,Ptr(hero));
    Put(hero,0x17C,Ptr(nativeManager));Put(nativeManager,4,deferEntry?std::uintptr_t(0):Ptr(grabAction));
    if(!deferEntry)Put(hero,0x1050,Ptr(actor));
}
std::uintptr_t __thiscall Create(void* h,unsigned id){assert(h==hero);
    if(id==NativeHostageAction::Grab){Put(grabAction,0,executable+0x3923E0);Put(grabAction,4,id);Put(grabAction,0x10,Ptr(hero));return Ptr(grabAction);}
    assert(id==NativeHostageAction::Release);
    Put(freeAction,0,executable+0x392438);Put(freeAction,4,id);Put(freeAction,0x0C,Ptr(hero));Put(freeAction,0x10,Ptr(actor));freeAction[0x14]=0;return Ptr(freeAction);}
void __thiscall Cleanup(void* a){assert(a==freeAction);++nativeCleanups;
    Put(hero,0x1050,std::uintptr_t(0));actor[0x9D9]&=~4;BoidSpeed(actor,1);Put(hero,0xB64,0u);
    if(releaseMovesVictim){
        float point[3]{};assert(ReadMemory(Ptr(heroGeometry)+0x24,point));
        Put(parentGeometry,0x24,point);Put(boid,0x1C,point);Put(boid,0x28,point);
    }
    if(!freeAction[0x14]){freeAction[0x14]=1;Message(actor,0x92D,nullptr,nullptr);}
}
bool __thiscall OriginalRelease(void*){++knockoutAnimations;return true;}
unsigned fatalDetaches=0,fatalCameraLeaves=0;
void __thiscall ClearShieldTarget(void* h,void* target){
    std::uintptr_t previous=0;
    assert(h==hero&&!target&&ReadMemory(Ptr(h)+0x1050,previous)&&previous==Ptr(actor));
    Put(hero,0x1050,std::uintptr_t(0));actor[0x9D9]&=~4u;++fatalDetaches;
}
void __thiscall LeaveForcedCamera(void* h){
    std::uintptr_t camera=0;int mode=0,stack=0;
    assert(h==hero&&ReadMemory(Ptr(h)+0xB50,camera)&&camera&&ReadMemory(camera+0xD0,mode)&&mode==1);
    assert(ReadMemory(camera+0xD4,stack));
    if(hero[0xFF5]){assert(hero[0xFF5]==1&&stack==2);Put(reinterpret_cast<void*>(camera),0xD0,2);Put(reinterpret_cast<void*>(camera),0xD4,0);}
    hero[0xFF5]=0;hero[0x104D]=1;++fatalCameraLeaves;
}
void __thiscall Queue(void* h,void* a){assert(h==hero);
    if(a==grabAction){assert(lease.hand==1||instantGrip);std::uintptr_t clip=0,victim=0;
        assert(ReadMemory(Ptr(a)+8,victim)&&victim==Ptr(actor)&&ReadMemory(Ptr(a)+0x0C,clip)&&clip==Ptr(header));
        Put(nativeManager,4,deferEntry?std::uintptr_t(0):Ptr(grabAction));if(!deferEntry)Put(hero,0x1050,Ptr(actor));return;}
    assert(a==freeAction);Put(nativeManager,4,Ptr(a));
    if(!deferRelease){assert(!ReleaseExecute(a,nullptr));ReleaseTerminate(a,nullptr);Put(nativeManager,4,std::uintptr_t(0));}}

}
unsigned pairOffsetCalls=0;
void __thiscall OriginalPairOffset(void*,float* point){++pairOffsetCalls;point[1]-=80;}
unsigned pairedIKCalls=0;
void __thiscall CaptorPoseCorrection(void*){++pairedIKCalls;Put(model,0x260,1.f);Put(model,0x270,1.f);Put(actor,0x9E0,1u);}
unsigned sampledClips=0;
std::uintptr_t __thiscall SurrenderClip(void*,const char* name){
    if(!std::strcmp(name,"/AI/Surrender")||!std::strcmp(name,"/AI/Surrender_Crouch"))return Ptr(header);
    assert(!std::strcmp(name,"/Human_Shield/Ambient")||!std::strcmp(name,"/Human_Shield/Reload_Down"));
    return 0;
}
void __thiscall InitClip(void* state){std::memset(state,0,0x1A0);}
void __thiscall DecodeClip(void* clip,void*,float frame,void* resource,unsigned groups){assert(clip==header&&frame>=0&&frame<19&&resource&&groups==0x22);++sampledClips;}
void __thiscall FitClip(void* clone,void*){std::uintptr_t bones=0;unsigned count=0;
    assert(ReadMemory(Ptr(clone)+0x294,bones)&&ReadMemory(Ptr(clone)+0x1FC,count)&&count==3);
    const float q[]{0,.38651027f,0,.93311833f},p[]{0,12,0}; // native compressed quaternion, 1% scale error
    for(unsigned i=1;i<2;++i){WriteMemory(bones+i*0x30,q);WriteMemory(bones+i*0x30+0x24,p);}}
unsigned entryCalls=0,alignCalls=0;
bool pushEntry=false;
void PushEntry(){
    float mover[3]{},victim[3]{};
    assert(ReadMemory(Ptr(heroGeometry)+0x24,mover)&&ReadMemory(Ptr(parentGeometry)+0x24,victim));
    mover[2]+=38;victim[2]-=35;
    Put(heroGeometry,0x24,mover);Put(parentGeometry,0x24,victim);
}
void __thiscall AlignEntry(void*){++alignCalls;}
bool __thiscall ExecuteEntry(void* object){++entryCalls;PairAlign(object,nullptr);if(pushEntry)PushEntry();return true;}
std::uintptr_t __thiscall EntryClip(void*,unsigned){return Ptr(header);}
void __thiscall MoveEntry(void*,float*,float* position,float*,float* next){
    next[0]=position[0];next[1]=position[1]+2;next[2]=position[2]+38;
}
unsigned playedFlags=0;
float playedStart=0,playedEnd=0,playedSpeed=0;
std::uintptr_t __thiscall PlayEntryTrack(void*,std::uintptr_t clip,unsigned flags,float start,float end,float speed){
    playedFlags=flags;playedStart=start;playedEnd=end;playedSpeed=speed;
    return clip;
}
void TestUpperSpine(){
    unsigned char actorModel[0x2A4]{},aliases[6]{},ancestors[5]{},palette[5*0x30]{};
    Put(actorModel,0xC,Ptr(aliases));Put(actorModel,0x10,Ptr(ancestors));
    Put(actorModel,0x294,Ptr(palette));Put(actorModel,0x1FC,5);
    aliases[2]=2;aliases[3]=3;ancestors[3]=2;
    const float spine[]{1,0,0,0,1,0,0,0,1,0,139,16};
    Put(palette,3*0x30,spine);
    float height=0,depth=0;
    assert(ReadUpperSpine(Ptr(actorModel),height,depth)&&std::fabs(height-1.39f)<.0001f&&std::fabs(depth-.16f)<.0001f);
    Put(palette,3*0x30+8,1.f); // Local/quaternion storage is not a matrix.
    assert(!ReadUpperSpine(Ptr(actorModel),height,depth));
    Put(palette,3*0x30,spine);ancestors[3]=1;
    assert(!ReadUpperSpine(Ptr(actorModel),height,depth));
}
int main(){
    TestUpperSpine();
    HostageRecovery::ViewGrace viewGrace;
    assert(viewGrace.Update(1,10,100,true,true));
    assert(viewGrace.Update(1,10,101,false,false,false,true));
    assert(viewGrace.Update(1,10,540,false,false,false,true));
    assert(!viewGrace.Update(1,10,541,false,false,false,true));
    assert(viewGrace.Update(1,10,550,true,true));
    assert(!viewGrace.Update(1,20,551,false,false,false,true));
    assert(viewGrace.Update(1,10,560,true,true));
    assert(!viewGrace.Update(1,10,561,false,false));
    instantGrip=false; // Keep the legacy-entry regression.
    auto* exe=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(exe);executable=Ptr(exe);
    auto table=exe+0x396334;Put(actor,0,Ptr(table));Put(actor,4,Ptr(geometry));Put(actor,0x6C,Ptr(model));Put(actor,0x924,100.f);Put(actor,0x928,100.f);actor[0x5E2]=1;Put(actor,0x5B0,1.f);
    for(const auto& entry:{std::pair<unsigned,unsigned>{0x120,0xE7770},{0x590,0x1059F0},{0x5C8,0x102460},{0x5A4,0x105970},{0x1F4,0x102A80},{0x1EC,0x116870}})Put(table,entry.first,executable+entry.second);
    const float identity[]{0,0,1,0,1,0,1,0,0};Put(geometry,0,identity);Put(bones,0,identity);Put(hero,4,Ptr(heroGeometry));Put(heroGeometry,0x3C,2u);Put(heroGeometry,0,identity);
    const float head[]{0,170,0};Put(bones,2*0x30+0x24,head);Put(model,0x1FC,3u);Put(model,0x294,Ptr(bones));Put(model,0xC,Ptr(lookup));lookup[5]=2;
    Put(exe,0x42083C,Ptr(gameData));Put(gameData,0xA40,Ptr(hero));Put(gameData,8,1u);Put(gameData,0xC,Ptr(actor));
    Put(exe,0x4BA0C0,std::uintptr_t(1));
    Put(actor,0x3F4,Ptr(boid));Put(boid,0x34,1.f);actor[0x8D8]=0x81;
    Put(boid,0,executable+0x380300);Put(exe,0x380300+0x1C,executable+0x186950);Put(exe,0x380300+0x18,executable+0x186C30);
    Put(boid,0x18,Ptr(locator));Put(boid,0xBC,Ptr(navigation));Put(navigation,0,executable+0x380400);
    Put(exe,0x380400+0x18,executable+0x180000);Put(exe,0x380400+0x50,executable+0x180100);
    const float floorOffset[]{0,-10,0};Put(boid,0x1C,floorOffset);
    Put(table,0x548,executable+0x116990);Put(group,0,executable+0x380000);Put(group,4,Ptr(parentGeometry));
    Put(exe,0x380000+0x9C,executable+0xEA7F0);Put(parentGeometry,0,identity);Put(parentGeometry,0x60,Ptr(group));Put(geometry,0x50,Ptr(parentGeometry));
    Put(exe,0x420820,Ptr(sys));Put(sys,0xB8,Ptr(manager));Put(manager,0x90,Ptr(root));Put(root,0,executable+0x380000);Put(exe,0x380000+0x264,executable+0xFD330);
    Put(exe,0x402CF8,static_cast<unsigned short>(1));Put(exe,0x402CFC,static_cast<unsigned short>(2));Put(header,4,static_cast<unsigned short>(20));Put(header,0x34,0u);
    Put(exe,0x402D00,static_cast<unsigned short>(3));Put(exe,0x402D04,static_cast<unsigned short>(4));Put(exe,0x402D08,static_cast<unsigned short>(5));
    resolve=Resolve;reference=Ref;stop=Stop;collision=Collision;flags=Flags;
    pathEnabled=PathEnable;boidSpeed=BoidSpeed;setActorPose=Place;teleportBoid=Teleport;disarm=Disarm;player=Ptr(hero);scene=0;now=GetTickCount();thread=GetCurrentThreadId();enabled=true;assert(Scene());
    originalMessage=Message;originalActorFrame=ActorUpdate;
    L::Frame f;f.player=player;f.playerPosition={0,0,.6f};f.eye={0,1.7f,.6f};f.hands[0].position={0,1.32f,.1f};
    // NPC bone translations are animation data, not reliable world contacts.
    // A translated actor must remain grabbable even with a stale origin bone.
    const float translated[]{1200,400,-2700};Put(geometry,0x24,translated);L::Actor translatedActor{};
    assert(Describe(71,translatedActor)&&translatedActor.root.x==12&&translatedActor.root.y==4&&translatedActor.root.z==-27);
    assert(std::fabs(translatedActor.head.y-5.65f)<.001f&&translatedActor.head.x==12&&translatedActor.head.z==-27);
    auto movedFrame=f;movedFrame.playerPosition={12,4,-26.4f};movedFrame.eye={12,5.7f,-26.4f};movedFrame.hands[0].position={12,5.27f,-26.9f};
    L::Actor selected{};assert(native.Find(movedFrame,0,engine.config,selected)&&selected.ref==71);
    Put(actor,0x414,translated);
    movedFrame.enabled=movedFrame.gameplay=movedFrame.focused=movedFrame.preview=true;
    movedFrame.hands[0].available=movedFrame.hands[0].valid=true;
    PreviewGrip(movedFrame);assert(current.hintRef==71&&current.hintHand==0);
    movedFrame.hands[0].down=true;
    PreviewGrip(movedFrame);assert(!current.hintRef&&current.hintHand==-1);
    movedFrame.hands[0].down=false;
    movedFrame.hands[0].position.y=4.88f;
    assert(native.Find(movedFrame,0,engine.config,selected)); // Lower torso, missed by the old two spheres.
    movedFrame.hands[0].position.x+=.6f;
    assert(!native.Find(movedFrame,0,engine.config,selected));
    movedFrame.hands[0].position.x-=.6f;wall=true;
    assert(!native.Find(movedFrame,0,engine.config,selected));wall=false;
    // Only bounded local height may move the contact zone. A crouched target
    // can be taken low even with the same actor root and no release lease.
    movedFrame.hands[0].position.y=4.51f;
    assert(!native.Find(movedFrame,0,engine.config,selected));
    const float crouchedHead[]{0,90,10};
    Put(bones,2*0x30+0x24,crouchedHead);
    assert(native.Find(movedFrame,0,engine.config,selected)&&selected.ref==71);
    Put(bones,2*0x30+0x24,translated);
    assert(!native.Find(movedFrame,0,engine.config,selected)); // Offscreen/stale world bone.
    // A kneeling actor leans away from its root. Aim for the posed upper
    // torso from behind, without expanding the contact around standing NPCs.
    Put(bones,2*0x30,identity);
    const float kneelingHead[]{0,65,-74};
    Put(bones,2*0x30+0x24,kneelingHead);
    movedFrame.hands[0].position={12,4.48f,-27.64f};
    assert(native.Find(movedFrame,0,engine.config,selected)&&selected.head.z<-27.7f);
    movedFrame.playerPosition.z=-27.6f;
    assert(!native.Find(movedFrame,0,engine.config,selected));
    movedFrame.playerPosition.z=-26.4f;
    wall=true;assert(!native.Find(movedFrame,0,engine.config,selected));wall=false;
    Put(bones,2*0x30+0x24,head);
    assert(!native.Find(movedFrame,0,engine.config,selected));
    // The same valid NPC may not have a fresh skeleton at all offscreen.
    Put(model,0x294,std::uintptr_t(0));assert(Describe(71,translatedActor));Put(model,0x294,Ptr(bones));
    const float zero[]{0,0,0};Put(geometry,0x24,zero);
    L::Actor a{};assert(native.Find(f,0,engine.config,a)&&a.ref==71);
    assert(native.Begin(a,0)&&begins==0&&observed==0&&disarms==1);
    // Real impact dispatch is preserved. No paired identity/animation is
    // supplied to the NPC, hero or scripts by the physical holding adapter.
    ActorMessage(actor,nullptr,0x923,nullptr,nullptr);assert(observed==1);
    assert(actor[0x5E2]==1);float hp=0;ReadMemory(Ptr(actor)+0x924,hp);assert(hp==100);
    float factor=1;ReadMemory(Ptr(boid)+0x34,factor);assert(factor==0&&actor[0x8D8]==1);
    std::uintptr_t untouched=1;ReadMemory(player+0x1050,untouched);assert(!untouched&&!(actor[0x9D9]&4));
    // The native operation can return AL=0 after updating the position. All
    // in-game placement callers ignore that flag; our old adapter dropped here.
    assert(!navigationFlag&&native.Guide(a,{.15f,0,0})&&placements==1&&teleports==1&&paths==0);
    L::Actor actual{};assert(Describe(71,actual)&&std::abs(actual.root.x-.15f)<.001f);
    // Rendering success alone is insufficient: native movement rebuilds the
    // placement from boid/navigation state on the next tick. It must persist.
    NativeMovementUpdate();assert(Describe(71,actual)&&std::abs(actual.root.x-.15f)<.001f&&std::abs(actual.root.y)<.001f);
    // A native hit reaction can replace an animation asynchronously after
    // message dispatch. Physical following must not overwrite its header or
    // completion stamp before damage/death has been processed.
    Put(model,0x24,Ptr(header));Put(model,0x24+0x1C,777u);
    pendingDamage=25;ActorFrame(actor,nullptr);
    assert(actorFrames==1&&current.npcFrames==0&&current.restrainedFrames==1&&Describe(71,actual)&&std::abs(actual.root.x-.15f)<.001f);
    std::uintptr_t animationHeader=0;unsigned animationStamp=0;
    assert(ReadMemory(Ptr(model)+0x24,animationHeader)&&animationHeader==Ptr(header));
    assert(ReadMemory(Ptr(model)+0x24+0x1C,animationStamp)&&animationStamp==777);
    assert(ReadMemory(Ptr(actor)+0x928,hp)&&hp==75);Put(actor,0x928,100.f);
    std::uintptr_t shield=1;assert(ReadMemory(Ptr(hero)+0x1050,shield)&&!shield&&!(actor[0x9D9]&4));
    Put(exe,0x5B1270,0xA120u);ActorMessage(actor,nullptr,0xA120,nullptr,nullptr);
    ActorMessage(actor,nullptr,0x921,nullptr,nullptr);
    assert(current.impactMessages==3&&observed==3);
    float boidPoint[3]{},trackerPoint[3]{};assert(ReadMemory(Ptr(boid)+0x1C,boidPoint)&&ReadMemory(Ptr(boid)+0x28,trackerPoint));
    assert(std::abs(boidPoint[1]+10)<.001f&&std::abs(trackerPoint[0]-15)<.001f&&std::abs(trackerPoint[1]+10)<.001f);
    const auto heldPlacements=placements;
    wall=true;assert(native.Guide(actual,{.25f,0,0})&&placements==heldPlacements);wall=false;
    ground=false;assert(native.Guide(actual,{.25f,0,0})&&placements==heldPlacements);ground=true;
    navigationAccepts=false;navigationFlag=true;
    assert(native.Guide(actual,{.25f,0,0})&&placements==heldPlacements); // Blocked movement retains the grip, without moving the model.
    navigationAccepts=true;navigationFlag=false;
    for(unsigned i=2;i<=5;++i){assert(native.Guide(actual,{.15f*i,0,0}));NativeMovementUpdate();
        assert(Describe(71,actual)&&std::abs(actual.root.x-.15f*i)<.001f);}
    navigationFloorSnap=10;navigationSideSnap=3;assert(native.Guide(actual,{.85f,0,0}));navigationFloorSnap=navigationSideSnap=0;
    NativeMovementUpdate();assert(Describe(71,actual)&&std::abs(actual.root.x-.88f)<.001f&&std::abs(actual.root.y-.10f)<.001f);
    navigationFloorSnap=10;
    for(unsigned i=0;i<6;++i){assert(Describe(71,actual));assert(native.Guide(actual,actual.root));
        assert(Describe(71,actual)&&std::abs(actual.root.y-.10f)<.001f);}
    navigationFloorSnap=0;
    groundHeight=35;assert(native.Guide(actual,actual.root));assert(Describe(71,actual)&&std::abs(actual.root.y-.45f)<.001f);
    groundHeight=-10;assert(native.Guide(actual,actual.root));assert(Describe(71,actual)&&std::abs(actual.root.y)<.001f);
    native.End(a);assert(ends==0&&begins==0&&observed==3&&animStops==0);ReadMemory(Ptr(boid)+0x34,factor);assert(factor==1&&actor[0x8D8]==0x81);
    assert(reactions==1&&reactionPending&&current.releaseReactions==1&&stops==0);
    ActorFrame(actor,nullptr);assert(!reactionPending&&processedReactions==1); // AI resumes after release.
    assert(!(actor[0x9D9]&4));assert(Damage(actor,10)==90&&damageCalls==1);Put(actor,0x928,100.f);
    assert(State(actor,2)==2&&stateCalls==1);actor[0x5E2]=1;
    assert(actor[0x5E2]==1);ReadMemory(Ptr(actor)+0x924,hp);assert(hp==100); // Grip release never invokes knockout.
    assert(native.Begin(a,1));Put(boid,0x34,.9f);native.End(a);ReadMemory(Ptr(boid)+0x34,factor);assert(factor==.9f);
    assert(native.Begin(a,0));alive=false;const auto oldStops=stops;native.End(a);assert(stops==oldStops);alive=true;
    Put(hero,0x1050,Ptr(actor));assert(!native.Begin(a,0));Put(hero,0x1050,std::uintptr_t(0));
    Put(boid,0,std::uintptr_t(0));assert(!native.Begin(actual,0));Put(boid,0,executable+0x380300);
    Put(boid,0xBC,std::uintptr_t(0));assert(!native.Begin(actual,0));Put(boid,0xBC,Ptr(navigation));
    actor[0x5E2]=2;assert(!Describe(71,a));actor[0x5E2]=1;
    Put(actor,0x928,0.f);assert(!Describe(71,a));Put(actor,0x928,100.f);
    assert(Describe(71,a)&&native.Begin(a,0));
    pendingDamage=150;const auto beforeFatalPlacements=placements;
    const auto previousFrames=actorFrames;ActorFrame(actor,nullptr);assert(actorFrames==previousFrames+1&&placements==beforeFatalPlacements);
    assert(!native.Read(a));native.End(a);float fatalHP=0;assert(ReadMemory(Ptr(actor)+0x928,fatalHP)&&fatalHP==-50&&actor[0x5E2]==0);
    assert(!begins&&!ends&&observed==3); // No lifecycle path sent a paired script command.
    // Native paired mode never drives the captive's transform or animation.
    actor[0x5E2]=1;Put(actor,0x928,100.f);assert(Describe(71,a));
    Put(hero,0,executable+0x390E8C);Put(exe,0x390E8C+0x390,executable+0x1F4F30);
    Put(exe,0x390E8C+0x37C,executable+0x1EC330);Put(exe,0x392438+8,executable+0x210F20);
    actor[0x8D8]|=0x80;
    Put(hero,0x17C,Ptr(nativeManager));moveMultiplier=MovementFactor;stopAnims=StopAll;
    releaseDelayMax=6000;Put(hero,0xE64,Ptr(header));Put(exe,0x3923E0+8,executable+0x210E00);
    nativeMode=true;startShield=StartShield;createAction=Create;queueAction=Queue;
    releaseCleanup=Cleanup;originalReleaseExecute=OriginalRelease;
    groundHeight=0; // Navigation floor is -10, but this model already stands on the physical floor.
    assert(native.Begin(a,0)&&nativeStarts==1&&NativeOwned());
    assert(lease.floorReady&&lease.floorOffset==0);
    float gripBasis[9]{},gripRoot[3]{},gripPalm[3]{};
    std::uintptr_t gripModel=0;
    actor[0x9D9]|=4;
    assert(!lease.confirmed&&ContactFrame(Ptr(hero),gripBasis,gripRoot,&gripModel)&&gripModel==Ptr(model));
    assert(BackContact(Ptr(hero),gripPalm)&&std::fabs(gripPalm[1]-gripRoot[1]-144.f)<.001f);
    assert(!BackContact(Ptr(actor),gripPalm));
    groundHeight=-10;lease.floorOffset=10; // Restore the existing stair/navigation regression baseline.
    // Entry action is removed once the paired movement owns the victim.
    Put(nativeManager,4,std::uintptr_t(0));actor[0x9D9]|=4;
    assert(NativeOwned()&&native.Read(a));
    assert(VisualHand(Ptr(model))==0&&VisualHand(Ptr(hero))==-1);
    lease.hand=1;assert(VisualHand(Ptr(model))==1);lease.hand=0;
    actor[0x5E2]=0;assert(VisualHand(Ptr(model))==-1);actor[0x5E2]=1;
    lease.releasing=true;assert(VisualHand(Ptr(model))==-1);lease.releasing=false;
    Put(exe,0x396334+0x238,executable+0x23BCC0);originalPairedIK=CaptorPoseCorrection;
    CaptorPoseCorrection(actor);const auto ikBefore=pairedIKCalls;float heldHealth=0;ReadMemory(Ptr(actor)+0x928,heldHealth);
    PairedIK(actor,nullptr);unsigned disabled=0,correction=9;float healthAfter=0;
    assert(pairedIKCalls==ikBefore&&current.skippedPairedIK==1);
    assert(ReadMemory(Ptr(model)+0x260,disabled)&&disabled==0xC0000000u);
    assert(ReadMemory(Ptr(model)+0x270,disabled)&&disabled==0xC0000000u);
    assert(ReadMemory(Ptr(actor)+0x9E0,correction)&&correction==0);
    assert((actor[0x9D9]&4)&&NativeOwned()&&ReadMemory(Ptr(actor)+0x928,healthAfter)&&healthAfter==heldHealth);
    lease.hand=1;PairedIK(actor,nullptr);assert(pairedIKCalls==ikBefore&&current.skippedPairedIK==2);lease.hand=0;
    PairedIK(hero,nullptr);assert(pairedIKCalls==ikBefore+1); // Other actors remain native.
    lease.releasing=true;PairedIK(actor,nullptr);assert(pairedIKCalls==ikBefore+2);lease.releasing=false;
    actor[0x5E2]=0;PairedIK(actor,nullptr);assert(pairedIKCalls==ikBefore+3);actor[0x5E2]=1;
    PairedIK(actor,nullptr);assert(ReadMemory(Ptr(actor)+0x9E0,correction)&&correction==0);
    float bindPose[3][7]{{0,0,0,1,0,0,0},{0,0,0,1,0,1,0},{0,0,0,1,0,2,0}};
    Put(model,4,Ptr(bindPose)); // bone 2 is an unanimated accessory
    const float matrixBone[]{0,0,1,0,1,0,1,0,0};Put(bones,2*0x30,matrixBone);
    unsigned char pool[8]{},resource[0x80]{},clipState[0x1A0]{};Put(model,0x298,Ptr(clipState));Put(pool,0,Ptr(header));Put(pool,4,1u);Put(exe,0x5AC998,Ptr(pool));
    Put(manager,0x18,Ptr(resource));Put(resource,0x10,Ptr(header));Put(header,4,static_cast<short>(20));Put(header,8,4u);
    sampleClip=DecodeClip;initSample=InitClip;fitSample=FitClip;const auto originalFind=findAnim;findAnim=SurrenderClip;
    unsigned char liveModel[sizeof(model)]{};std::memcpy(liveModel,model,sizeof(model));
    CaptureUpperAnimation();const auto& raised=lease.upper.keys[3];
    assert(sampledClips==4&&raised.count==3&&std::fabs(raised.q[1][1]-.38268343f)<.001f);
    assert(raised.q[2][3]==1&&raised.p[2][1]==2); // bind local, never model-space matrix
    assert(std::memcmp(model,liveModel,sizeof(model))==0);CaptureUpperAnimation();assert(sampledClips==4);findAnim=originalFind;
    // Fast-forward only this lease's active entry slots; leave callback ownership native.
    unsigned char heroModel[0x300]{};std::uintptr_t savedHeroModel=0;
    ReadMemory(Ptr(hero)+0x6C,savedHeroModel);Put(hero,0x6C,Ptr(heroModel));
    for(auto* m:{model,heroModel}){Put(m,0xD8,std::uint8_t(1));Put(m,0xD4,std::uint8_t(0));Put(m,0x24,Ptr(header));Put(m,0x3C,3u);Put(m,0x28,0.f);}
    Put(grabAction,0x0C,Ptr(header));originalGrabExecute=ExecuteEntry;originalPairAlign=AlignEntry;originalClipById=EntryClip;
    Put(heroGeometry,0x60,Ptr(hero));Put(geometry,0x60,Ptr(actor));
    Put(nativeManager,4,Ptr(grabAction));
    auto stillAtEntry=[&]{
        float h[3]{},v[3]{};
        assert(ReadMemory(Ptr(heroGeometry)+0x24,h)&&ReadMemory(Ptr(parentGeometry)+0x24,v));
        return L::Length(L::Flat(Vector(h)-Vector(lease.entry.hero.position)))<.001f&&
            L::Length(L::Flat(Vector(v)-Vector(lease.entry.captive.position)))<.001f;
    };
    instantGrip=pushEntry=true;
    assert(GrabExecute(grabAction,nullptr)&&entryCalls==1&&alignCalls==0&&lease.entry.action&&stillAtEntry());
    PushEntry();StabilizeEntry();assert(lease.entry.action&&stillAtEntry());
    std::uintptr_t idleAction[2]{};
    for(unsigned frame=0;frame<3;++frame){
        Put(nativeManager,4,frame==1?std::uintptr_t(0):Ptr(idleAction));
        PushEntry();StabilizeEntry();
        assert(lease.entry.action&&lease.entry.linked&&stillAtEntry());
    }
    Put(nativeManager,4,std::uintptr_t(0));
    const auto finalEntry=lease.entry;
    originalEntryMovement=MoveEntry;
    float motionIn[]{finalEntry.hero.position[0],75,finalEntry.hero.position[2]+38},motionOut[3]{};
    float motionBasis[9]{},nextBasis[9]{};
    ApplyEntryMovement(hero,motionBasis,motionIn,nextBasis,motionOut,false);
    assert(motionOut[2]==finalEntry.hero.position[2]+76);
    ApplyEntryMovement(hero,motionBasis,motionIn,nextBasis,motionOut,true);
    assert(motionIn[2]==finalEntry.hero.position[2]&&motionOut[2]==motionIn[2]&&motionOut[1]==77);
    lease.entry.linkedTick=GetTickCount()-161;
    PushEntry();StabilizeEntry();
    float finalHero[3]{};
    assert(!lease.entry.action&&ReadMemory(Ptr(heroGeometry)+0x24,finalHero)&&finalHero[2]>finalEntry.hero.position[2]+37);
    Put(heroGeometry,0x24,finalEntry.hero.position);
    Put(parentGeometry,0x24,finalEntry.captive.position);
    pushEntry=false;
    float entryFrame=0;assert(ReadMemory(Ptr(heroModel)+0x28,entryFrame)&&std::fabs(entryFrame-18.99f)<.001f);
    assert(ReadMemory(Ptr(model)+0x28,entryFrame)&&std::fabs(entryFrame-18.99f)<.001f&&NativeOwned());

    // The start is changed before native code initializes and samples the
    // track, even if the model has not sorted its active animation slots.
    unsigned char extraClip[8]{};Put(extraClip,4,static_cast<short>(20));
    originalPlayAnimation=PlayEntryTrack;
    fastEntry={Ptr(grabAction),Ptr(header),Ptr(extraClip)};
    assert(PlayEntryAnimation(hero,Ptr(header),1,0,19,1,executable+0x210E3E)==Ptr(header));
    assert(fastEntry.heroStarted&&!fastEntry.captiveStarted&&playedFlags==3&&std::fabs(playedStart-18.99f)<.001f&&playedEnd==19&&playedSpeed==1);
    PlayEntryAnimation(actor,Ptr(extraClip),1,0,19,1,executable+0x102AFF);
    assert(fastEntry.captiveStarted&&playedFlags==3&&std::fabs(playedStart-18.99f)<.001f);
    PlayEntryAnimation(actor,Ptr(header),1,0,19,1,executable+0x102AFF);
    assert(playedFlags==1&&playedStart==0);
    PlayEntryAnimation(hero,Ptr(header),1,0,19,1,executable+0x102AFF);
    assert(playedFlags==1&&playedStart==0);
    fastEntry={};
    PlayEntryAnimation(hero,Ptr(header),1,0,19,1,executable+0x210E3E);
    assert(playedFlags==1&&playedStart==0);
    originalPlayAnimation=nullptr;

    instantGrip=false;PairAlign(grabAction,nullptr);assert(alignCalls==1);
    assert(GrabExecute(grabAction,nullptr)&&entryCalls==2&&alignCalls==2);
    originalClipById=nullptr;Put(hero,0x6C,savedHeroModel);std::memcpy(model,liveModel,sizeof(model));
    const float separatedHero[]{400,0,0};Put(heroGeometry,0x24,separatedHero);assert(native.Read(a)); // Physical hand may lead sideways without a fixed separation cap.
    const float joinedHero[]{0,0,0};Put(heroGeometry,0x24,joinedHero);assert(native.Read(a));
    const auto beforeNativePlacement=placements;assert(native.Guide(a,{100,100,100}));
    pendingDamage=25;ActorFrame(actor,nullptr);assert(placements==beforeNativePlacement);
    assert(ReadMemory(Ptr(actor)+0x928,hp)&&hp==75);
    // Inventory/equipment requests a native release, but grip is still held.
    auto inventoryRelease=Create(hero,NativeHostageAction::Release);
    assert(!ReleaseExecute(reinterpret_cast<void*>(inventoryRelease),nullptr));
    ReleaseTerminate(reinterpret_cast<void*>(inventoryRelease),nullptr);
    assert(NativeOwned()&&lease.signalled&&nativeCleanups==0&&!delayedStun);
    findAnim=FindSurrender;blendPose=BlendSurrender;Put(exe,0x396334+0x204,executable+0x116080);
    // Stock release can snap the separated captive back onto the hero.
    const float separatedBasis[]{0,0,1,0,1,0,-1,0,0},separatedPoint[]{0,0,-55};
    float releaseFloor[3]{};
    Put(parentGeometry,0x24,separatedPoint);
    assert(CommitPairPosition(Ptr(actor),separatedBasis,releaseFloor,ReadPairRoot())&&releaseFloor[2]==-55);
    L::Actor separatedCaptive{};assert(Describe(71,separatedCaptive));
    const auto separatedNavigation=Vector(releaseFloor)*(1/scale);
    const auto beforeEnds=ends;manager[0xBC]=1;native.End(a);
    assert(releaseTicket.hero==player&&nativeCleanups==0); // Grip-up while inventory pauses the scene.
    releaseMovesVictim=true;
    manager[0xBC]=0;ServiceRelease();assert(nativeCleanups==2&&ends==beforeEnds&&!knockoutAnimations);
    releaseMovesVictim=false;
    L::Actor releasedCaptive{};L::V releasedNavigation{};
    assert(Describe(71,releasedCaptive)&&L::Length(releasedCaptive.root-separatedCaptive.root)<.001f);
    assert(BoidPosition(Ptr(boid),releasedNavigation)&&L::Length(releasedNavigation-separatedNavigation)<.001f);
    ActorFrame(actor,nullptr); // Script notifications can stun on a later frame.
    assert(!delayedStun&&!releaseTicket.hero&&!NativeOwned()&&actor[0x5E2]==1);
    assert(ReadMemory(Ptr(actor)+0x928,hp)&&hp==75); // Cleanup did not stun, heal or damage the NPC.
    assert(waiting.actor.ref==71&&waiting.animation==Ptr(header)&&waitPoses==3);
    ReadMemory(Ptr(actor)+0x5B0,factor);assert(factor==0&&!(actor[0x8D8]&0x80));
    L::Actor beforeWait{};assert(Describe(71,beforeWait));animationRootMotion=true;
    for(unsigned i=0;i<20;++i){ActorFrame(actor,nullptr);L::Actor after{};assert(Describe(71,after));
        assert(L::Length(after.root-beforeWait.root)<.001f);L::V navigation{};assert(BoidPosition(Ptr(boid),navigation));
        assert(L::Length(navigation-waiting.navigation)<.001f);}
    animationRootMotion=false;
    for(unsigned i=0;i<50;++i){now+=100;UpdateWaiting(false);}assert(waiting.actor.ref==71);
    manager[0xBC]=1;now+=10000;UpdateWaiting(false);assert(waiting.actor.ref==71);
    manager[0xBC]=0;now+=8000;UpdateWaiting(false);assert(waiting.actor.ref==71); // No callbacks while inventory paused.
    for(unsigned i=0;i<10;++i){now+=100;UpdateWaiting(false);}assert(!waiting.actor.ref);
    ReadMemory(Ptr(boid)+0x34,factor);assert(factor==1&&(actor[0x8D8]&0x80));
    auto staleRelease=a;staleRelease.root.x+=4.f;
    onlyReloadDown=true;StartWaiting(staleRelease);onlyReloadDown=false;
    assert(waiting.crouched&&waiting.animation==Ptr(header)&&L::Length(waiting.actor.root-beforeWait.root)<.001f);
    const float distantPoint[]{300,0,0};Put(heroGeometry,0x24,distantPoint);
    for(unsigned i=0;i<59;++i){now+=100;UpdateWaiting(false);}
    assert(waiting.actor.ref==71); // Even outside the nearby radius, keep the reload window.
    now+=100;UpdateWaiting(false);assert(!waiting.actor.ref);
    const float closePoint[]{0,0,0};Put(heroGeometry,0x24,closePoint);
    StartWaiting(a);const auto blendsBeforeDamage=waitPoses,stopsBeforeDamage=animStops;
    pendingDamage=10;ActorFrame(actor,nullptr);
    assert(ReadMemory(Ptr(actor)+0x928,hp)&&hp==65&&actor[0x5E2]==1&&waiting.actor.ref==71&&
           waitPoses==blendsBeforeDamage&&animStops==stopsBeforeDamage);
    L::Actor hitWaiting{};assert(Describe(71,hitWaiting)&&L::Length(hitWaiting.root-beforeWait.root)<.001f);
    now+=301;ActorFrame(actor,nullptr);
    assert(waiting.actor.ref==71&&waitPoses==blendsBeforeDamage+1);
    StartWaiting(a);pendingDamage=100;ActorFrame(actor,nullptr);assert(!waiting.actor.ref&&actor[0x5E2]==0);
    actor[0x5E2]=1;Put(actor,0x928,75.f);

    StartWaiting(a);assert(waiting.actor.ref==71&&waiting.crouched);
    Put(nativeManager,4,Ptr(freeAction));assert(!native.Begin(a,1)&&waiting.actor.ref&&!waiting.preparing);
    Put(nativeManager,4,std::uintptr_t(0));
    const auto startsBeforeRetry=nativeStarts;
    auto lowGrip=f;
    assert(Describe(71,selected));
    lowGrip.playerPosition=selected.root+L::V{0,0,.55f};
    lowGrip.eye=lowGrip.playerPosition+L::V{0,1.65f,0};
    lowGrip.hands[1].position=selected.root+L::V{0,.51f,.16f};
    deferEntry=true;
    assert(native.Find(lowGrip,1,engine.config,selected));
    assert(!native.Begin(selected,1)&&waiting.actor.ref&&waiting.preparing&&!waiting.animation);
    ActorFrame(actor,nullptr);
    assert(native.Find(lowGrip,1,engine.config,selected));
    assert(!native.Begin(selected,1)&&nativeStarts==startsBeforeRetry);
    now+=500;assert(!native.Begin(selected,1));
    ActorFrame(actor,nullptr);assert(native.Find(lowGrip,1,engine.config,selected));
    assert(native.Begin(selected,1)&&!waiting.actor.ref&&nativeStarts==startsBeforeRetry);

    Put(nativeManager,4,std::uintptr_t(0));assert(native.Read(a));
    Put(hero,0x1050,Ptr(actor));actor[0x9D9]|=4;unsigned char movement[0x70]{};
    ShieldMovement(movement,nullptr);float speed=0;assert(ReadMemory(Ptr(movement)+0x64,speed)&&speed==.3f);
    // Native motion preserves vertical input and transforms both stick axes
    // by the captor rather than the moving camera, wrist or native keyboard.
    unsigned char pairedMovement[0x600]{};
    Put(pairedMovement,0,executable+0x395D04);
    Put(exe,0x395D04+0x6C,executable+0x220810);
    Put(exe,0x395D04+0x48,executable+0x228050);
    Put(pairedMovement,0x38,Ptr(hero));
    Put(sys,0x50,1.f/60.f);
    assert(std::fabs(NativeStepFactor(Ptr(pairedMovement))-1.f)<.001f);
    Put(pairedMovement,0x4C,1.f/30.f);
    assert(std::fabs(NativeStepFactor(Ptr(pairedMovement))-2.f)<.001f);
    Put(pairedMovement,0x4C,0.f);
    Put(parentGeometry,0,identity);
    Put(parentGeometry,0x24,zero);
    const float heroNear[]{0,0,55};
    Put(heroGeometry,0x24,heroNear);
    Put(boid,0x1C,floorOffset);
    originalShieldDirection=OriginalDirection;
    lease.confirmed=true;
    lease.signalled=true;
    pairInputValid=movementValid=true;
    movementTick=GetTickCount();
    originalShieldReloadDown=OriginalShieldReloadDown;
    std::uintptr_t previousShieldController=0;
    ReadMemory(Ptr(hero)+0x5F4,previousShieldController);
    Put(hero,0x5F4,Ptr(pairedMovement));
    assert(LinkedPair());
    ShieldReloadDown(pairedMovement,nullptr);
    assert(shieldReloadDownCalls==0);
    ShieldReloadDown(actor,nullptr);
    assert(shieldReloadDownCalls==1);
    Put(hero,0x5F4,previousShieldController);
    requestedMovement={-1,0,0};
    float motion[3]{},rotation[3]{};
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(directionCalls==1&&std::fabs(motion[0]-2.2f)<.001f&&motion[1]==.25f&&motion[2]==0&&rotation[0]==7);
    // Stable animation choice must affect the native movement descriptor.
    Put(pairedMovement,0x1B4,2.f/1.2f);
    Put(pairedMovement,0x1CC,Ptr(header));
    Put(pairedMovement,0x214,2.f/1.2f);
    Put(pairedMovement,0x22C,Ptr(header));
    lease.walk={};
    requestedMovement={.8f,0,1};
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    std::uintptr_t selectedDescriptor=0;
    assert(ReadMemory(Ptr(pairedMovement)+0x58,selectedDescriptor)&&selectedDescriptor==Ptr(pairedMovement)+0x1B4);
    assert(motion[0]<0&&motion[2]<0&&std::fabs(motion[0]/motion[2]-.8f)<.001f);
    requestedMovement={1,0,.1f};
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    lease.walk.since=GetTickCount()-61;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(ReadMemory(Ptr(pairedMovement)+0x58,selectedDescriptor)&&selectedDescriptor==Ptr(pairedMovement)+0x214);
    nativeMotionSpeed=.3f;
    requestedMovement={.8f,0,.8f};
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(std::fabs(std::hypot(motion[0],motion[2])-2.2f)<.001f);
    unsigned char primaryMovement[0x1D0]{};
    Put(hero,0x5DC,Ptr(primaryMovement));Put(primaryMovement,0,executable+0x380100);
    Put(exe,0x380100+0x6C,executable+0x21DF30);
    Put(primaryMovement,0x38,Ptr(hero));Put(primaryMovement,0x44,3u);
    Put(primaryMovement,0x1B4,2.6f);Put(primaryMovement,0x1CC,Ptr(header));
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(std::fabs(std::hypot(motion[0],motion[2])-2.2f)<.001f); // Standing walk has no effect on the paired stride.
    requestedMovement={0,0,.5f};
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(std::fabs(motion[2]+1.1f)<.001f); // Analog gait remains proportional.
    Put(primaryMovement,0x38,Ptr(actor));
    nativeMotionSpeed=2;

    requestedMovement={0,0,1};
    sideWall=true;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[0]==0&&motion[2]==0&&rotation[1]==0); // Only the outer edge catches the jamb.
    sideWall=false;
    ground=false;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==0); // Do not advance the player past a missing floor under the NPC.
    ground=true;
    ledge=true;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(std::fabs(motion[2]+1.1f)<.001f); // Stop on a safe half step before a missing floor.
    ledge=false;
    movementValid=false;
    requestedTurn=1;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[0]==0&&motion[2]==0&&std::fabs(rotation[1]-HostageWalk::FullStickTurnPerFrame)<.001f);
    requestedTurn=-1;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(std::fabs(rotation[1]+HostageWalk::FullStickTurnPerFrame)<.001f);
    requestedTurn=.18f;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(rotation[1]>0&&rotation[1]<.002f); // Responsive but proportional near center.
    wall=true;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(rotation[1]==0); // There is no independent turn through the obstacle.
    wall=false;
    movementValid=true;
    requestedTurn=1;
    turnWall=true;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]<0&&rotation[1]==0);
    turnWall=false;
    forwardWall=true;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==0&&rotation[1]>0&&pairStepClip<0);
    requestedTurn=0;
    requestedMovement={.7f,0,1};
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[0]<0&&std::fabs(motion[2])<.001f&&rotation[1]==0&&pairStepClip==2);
    forwardWall=false;
    Put(hero,0x3D8,1u);
    movementTick=GetTickCount()-101;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[0]==0&&motion[2]==0&&rotation[1]==0); // Stale input cannot move the pair.
    movementTick=GetTickCount();
    pairInputValid=false;
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==0&&rotation[1]==0); // Paused or otherwise unavailable input.
    assert(ReadMemory(Ptr(pairedMovement)+0x58,selectedDescriptor)&&selectedDescriptor==Ptr(pairedMovement)+0x4D4);
    Put(hero,0x3D8,0u);
    Put(pairedMovement,0x38,Ptr(actor));
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==2);
    Put(pairedMovement,0x38,Ptr(hero));
    Put(exe,0x395D04+0x48,executable+0x199A0);
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==2); // Other movement states remain native.
    Put(exe,0x395D04+0x48,executable+0x228050);

    // The native helper supplies the captor floor. The integrated basis is
    // available only at the paired SetPose site, where the NPC lead is applied.
    originalPairOffset=OriginalPairOffset;
    lease.tick=GetTickCount();
    lease.floorReady=true;
    lease.floorOffset=10;
    Put(geometry,0x3C,2u);
    Put(heroGeometry,0x3C,2u);
    pairPersistentSelf=true;
    lease.hand=0;
    gripFrame.tick=GetTickCount();
    gripFrame.hands[0].valid=gripFrame.hands[0].down=true;
    gripFrame.hands[0].position={2.f,1.2f,.12f};
    float pairPoint[]{0,80,55};
    const auto pairTeleports=teleports;
    PairOffset(pairedMovement,nullptr,pairPoint);
    assert(pairOffsetCalls==1&&pairPoint[0]==0&&pairPoint[1]==0&&pairPoint[2]==55&&teleports==pairTeleports);

    // The paired call commits model pose and navigation in the same operation.
    const float turned[]{-1,0,0,0,1,0,0,0,1};
    float unrelated[]{1,2,3};
    assert(!PlacePair(Ptr(actor),identity,unrelated,executable+0x228110));
    assert(!PlacePair(Ptr(hero),turned,pairPoint,executable+0x228110));
    assert(!PlacePair(Ptr(actor),turned,pairPoint,executable+0x228111));
    assert(PlacePair(Ptr(actor),turned,pairPoint,executable+0x228110));
    float placedBasis[9]{},placedRoot[3]{};
    assert(ReadActorWorldRoot(Ptr(actor),[](auto at,auto& value){return ReadMemory(at,value);},placedBasis,placedRoot));
    assert(std::memcmp(placedBasis,turned,sizeof(turned))==0&&placedRoot[1]==groundHeight+10&&
        pairPoint[1]==groundHeight&&teleports==pairTeleports+1);
    // The captor differs from the already integrated matrix. The NPC must
    // follow that completed turn with the same separation in its pose and goal.
    const float lead=CaptiveLeadMeters*scale;
    assert(std::fabs(placedRoot[0]-lead)<.001f&&placedRoot[2]==55&&pairPoint[0]==placedRoot[0]&&pairPoint[2]==placedRoot[2]);
    float avoidance=1;
    assert(lease.avoidanceSaved&&ReadMemory(Ptr(boid)+0x34,avoidance)&&avoidance==0);
    unsigned restored=0;
    assert(ReadMemory(Ptr(geometry)+0x3C,restored)&&restored==2u);
    assert(ReadMemory(Ptr(heroGeometry)+0x3C,restored)&&restored==2u);
    assert(!PlacePair(Ptr(actor),turned,pairPoint,executable+0x228110));
    Put(boid,0x28,pairPoint);
    NativeMovementUpdate();
    float persisted[3]{};
    assert(ReadMemory(Ptr(parentGeometry)+0x24,persisted));
    assert(std::fabs(persisted[0]-lead)<.001f&&persisted[2]==55);

    const auto commit=[&](float point[3]){
        const auto count=placements;
        PairOffset(pairedMovement,nullptr,point);
        const float captor[]{point[0],point[1],point[2]};
        assert(PlacePair(Ptr(actor),identity,point,executable+0x228110));
        if(placements!=count)Put(heroGeometry,0x24,captor);
    };

    // A stationary hand slide only moves the live captive, with one bounded
    // adjustment per tracked sample. The game still owns both animations.
    Put(heroGeometry,0x24,heroNear);
    Put(parentGeometry,0,identity);Put(parentGeometry,0x24,zero);
    Put(boid,0x1C,floorOffset);Put(boid,0x28,floorOffset);
    lease.entry={};
    L::Frame wrist{};wrist.pairInputValid=true;wrist.eye={0,1.6f,.55f};
    wrist.hands[0]={{0,1.3f,.30f},true,true,true};
    wrist.hands[0].direction={0,0,-1};
    const auto wristTick=GetTickCount();
    wrist.tick=wristTick-50;UpdatePairGrip(wrist);
    float wristStart[]{0,80,55};commit(wristStart);
    assert(std::fabs(wristStart[0])<.001f);
    wrist.hands[0].position.x+=.32f;
    wrist.tick=wristTick;UpdatePairGrip(wrist);
    float wristRight[]{0,80,55};commit(wristRight);
    assert(std::fabs(wristRight[0]-6.25f)<.02f&&std::fabs(wristRight[2])<.02f);
    float wristSameSample[]{0,80,55};commit(wristSameSample);
    assert(std::fabs(wristSameSample[0]-wristRight[0])<.001f);
    assert(ReadMemory(Ptr(heroGeometry)+0x24,persisted)&&persisted[0]==0&&persisted[2]==55);

    const auto translationMotion=lease.gripMotion;
    // The native camera-based flip must leave an opponent's actual projectile
    // vector intact during a paired controller shot, and nothing else.
    {
        Coli shot{};shot.delta[2]=-100;
        const unsigned weapon=123;
        std::uint32_t packet[]{Ptr(&shot),0,weapon,72};
        Put(hero,0x3A8,weapon);
        assert(!PairedProjectileDirection(actor,packet));
        auto* opponent=actor+0x50;
        assert(PairedProjectileDirection(opponent,packet)==Ptr(shot.delta));
        packet[3]=71;assert(!PairedProjectileDirection(opponent,packet));packet[3]=72;
        packet[2]=124;assert(!PairedProjectileDirection(opponent,packet));packet[2]=weapon;
        originalNegateVector=Invert;originalProjectileHit=NativeProjectile;projectileNegateReturn=0x12345;
        ProjectileHit(opponent,nullptr,packet);assert(shot.delta[2]==-100&&!pairedProjectileDirection);
        ProjectileHit(actor,nullptr,packet);assert(shot.delta[2]==100&&!pairedProjectileDirection);
        pairedProjectileDirection=Ptr(shot.delta);
        ProjectileDirection(shot.delta,0x12346);assert(shot.delta[2]==-100);
        pairedProjectileDirection=0;
        ProjectileDirection(shot.delta,projectileNegateReturn);assert(shot.delta[2]==100);
        projectileNegateReturn=0;originalNegateVector=nullptr;originalProjectileHit=nullptr;Put(hero,0x3A8,0u);
    }
    lease.gripMotion={};
    wrist.hands[0].direction={-.5f,0,-.866f};wrist.look={0,0,-1};
    UpdatePairGrip(wrist);
    const float pointed=lease.gripMotion.yaw;
    wrist.look={1,0,0};++wrist.tick;UpdatePairGrip(wrist);
    assert(lease.gripMotion.yaw==pointed&&std::fabs(pointed-std::atan2(-.5f,-.866f))<.001f);
    wrist.tick+=16;UpdatePairGrip(wrist);
    float wristBasis[9]{};
    PlaceCaptiveHeading(identity,{6,80,0},identity,lease.gripMotion,wrist.tick,wristBasis);
    assert(std::fabs(wristBasis[0]-identity[0])>.03f);
    requestedMovement={};requestedTurn=0;movementValid=false;pairInputValid=true;movementTick=GetTickCount();
    ShieldDirection(pairedMovement,nullptr,identity,heroNear,motion,rotation);
    assert(rotation[1]==0&&motion[0]==0&&motion[2]==0); // The captor responds only to stick turning.
    requestedLook={.06f,0,-.9982f};
    ShieldDirection(pairedMovement,nullptr,identity,heroNear,motion,rotation);
    assert(rotation[1]==0&&visualIdle);
    requestedLook={1,0,0};
    ShieldDirection(pairedMovement,nullptr,identity,heroNear,motion,rotation);
    std::uintptr_t gazeDescriptor=0;
    assert(rotation[1]!=0&&pairLookTurn&&motion[0]==0&&motion[2]==0&&visualIdle&&pairVisualGait==0&&
        ReadMemory(Ptr(pairedMovement)+0x58,gazeDescriptor)&&gazeDescriptor==Ptr(pairedMovement)+0x4D4);
    requestedLook={};pairLookTurn=followingLook=false;
    Put(parentGeometry,0,wristBasis);
    ++wrist.calibration;UpdatePairGrip(wrist);
    L::V captiveFacing{};assert(PairForward(wristBasis,captiveFacing));
    assert(std::fabs(BodyHeading::Wrap(lease.gripMotion.yaw-PairYaw(captiveFacing)))<.001f&&lease.gripMotion.tracking);
    --wrist.calibration;wrist.tick=wristTick;wrist.look={};wrist.hands[0].direction={0,0,-1};
    Put(parentGeometry,0,identity);
    lease.gripMotion=translationMotion;
    PlaceCaptiveHeading(identity,{6,80,0},identity,lease.gripMotion,wristTick+101,wristBasis);
    assert(std::memcmp(wristBasis,identity,sizeof(identity))==0);

    // A slow game frame does not create a different neutral point while the
    // same controller is still tracked. Its return has the usual speed cap.
    wrist.hands[0].position.x-=.32f;
    wrist.tick=GetTickCount();lease.gripMotion.sampleTick=wrist.tick-1000;
    wrist.pairInputValid=false;wrist.pairPoseGap=true;wrist.hands[0].valid=false;UpdatePairGrip(wrist);
    assert(lease.gripMotion.tracking&&lease.gripMotion.stepLimit==0);
    wrist.pairInputValid=true;wrist.pairPoseGap=false;wrist.hands[0].valid=true;UpdatePairGrip(wrist);
    float wristRecentered[]{0,80,55};commit(wristRecentered);
    assert(std::fabs(wristRecentered[0])<.001f);
    wrist.hands[0].position.x+=.32f;
    wrist.tick=GetTickCount();lease.gripMotion.sampleTick=wrist.tick-50;UpdatePairGrip(wrist);
    float wristBeforeWall[]{0,80,55};commit(wristBeforeWall);
    assert(std::fabs(wristBeforeWall[0]-wristRight[0])<.001f);

    // A wrist against a wall cannot block an otherwise clear stick retreat.
    wrist.tick=GetTickCount()-1;lease.gripMotion.sampleTick=wrist.tick-50;UpdatePairGrip(wrist);
    turnWall=true;
    pairInputValid=movementValid=true;requestedMovement={0,0,-.5f};movementTick=GetTickCount();
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]>.4f);
    float wristRetreat[]{0,80,55+motion[2]};commit(wristRetreat);
    assert(std::fabs(wristRetreat[0]-wristRight[0])<.001f&&wristRetreat[2]>.4f);
    turnWall=false;

    // A navigation projection that leaves the captive behind cannot keep
    // stretching an already long hold. Its wrist can still pull it back in.
    {
        const float distant[]{0,0,-40},distantNav[]{0,-10,-40};
        Put(heroGeometry,0x24,heroNear);Put(parentGeometry,0x24,distant);Put(boid,0x1C,distantNav);
        lease.gripMotion.desired={0,0,-.5f};
        lease.gripMotion.blockedNavigation=true;
        lease.gripMotion.sampleTick=GetTickCount();
        lease.gripMotion.stepLimit=.0625f;
        movementTick=GetTickCount();
        ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
        assert(motion[2]==0);
        float inward[]{0,80,55};commit(inward);
        assert(inward[2]>-33.f&&inward[2]<-29.f&&!lease.gripMotion.blockedNavigation);
    }

    // A controller handoff and a menu pause both preserve the live formation.
    lease.hand=1;wrist.hands[1]={{-.23f,1.2f,.29f},true,true,true};
    wrist.tick=GetTickCount();UpdatePairGrip(wrist);
    assert(lease.gripMotion.tracking&&lease.gripMotion.hand==1&&lease.gripMotion.stepLimit==0);
    wrist.pairInputValid=false;UpdatePairGrip(wrist);
    assert(!lease.gripMotion.tracking&&lease.gripMotion.stepLimit==0);
    lease.hand=0;lease.gripMotion={};
    Put(heroGeometry,0x24,heroNear);

    // Even a hold starting below the new contact clearance can slide to the
    // side. A diagonal inward pull cannot bring the palm closer to 47.
    const float nearWristCaptive[]{0,0,19},nearWristBoid[]{0,-10,19};
    Put(parentGeometry,0x24,nearWristCaptive);Put(boid,0x1C,nearWristBoid);Put(boid,0x28,nearWristBoid);
    const auto savedDepth=lease.contact.depth;lease.contact.depth=.33f;
    wrist.pairInputValid=true;wrist.hands[0].position={.09f,1.3f,.40f};
    wrist.tick=GetTickCount()-50;UpdatePairGrip(wrist);
    wrist.hands[0].position.x+=.2f;wrist.hands[0].position.z+=.2f;
    wrist.tick=GetTickCount();UpdatePairGrip(wrist);
    float inwardSlide[]{0,80,55};commit(inwardSlide);
    assert(inwardSlide[0]>2&&std::fabs(inwardSlide[2]-19)<.001f);
    lease.contact.depth=savedDepth;lease.gripMotion={};

    // A linked target must get the first VR pose before Tick() sees the
    // acquisition. The wall lies between its current 40 cm lead and the
    // conventional 55 cm goal. Retreat is allowed without needing that goal.
    const float closeCaptive[]{0,0,15},closeBoid[]{0,-10,15};
    Put(parentGeometry,0,identity);Put(parentGeometry,0x24,closeCaptive);
    Put(boid,0x1C,closeBoid);Put(boid,0x28,closeBoid);
    lease.confirmed=false;
    // A wall hit only by the weapon-contact mask is beyond the intended
    // root, but already inside the moving captive's front edge.
    pairDoor=-5;
    {
        PairQuery query;assert(query.Begin(player,lease.actor.object));
        assert(PairPathClear({0,0,15},{0,0,13}));
        assert(!CaptivePathClear({0,0,15},{0,0,13},{0,0,-1}));
        assert(CaptivePathClear({0,0,15},{0,0,17},{0,0,-1}));
    }
    pairDoor=14;
    float firstPair[]{0,80,55};
    commit(firstPair);
    assert(std::fabs(firstPair[2]-15)<.001f);
    pairInputValid=movementValid=true;requestedMovement={0,0,-.5f};movementTick=GetTickCount();
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]>.4f&&rotation[1]==0);
    float retreat[]{0,80,55+motion[2]};
    commit(retreat);
    assert(retreat[2]>15&&retreat[2]<15+motion[2]);
    requestedMovement={0,0,1};movementTick=GetTickCount();
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==0);
    pairDoor=0;pairInputValid=false;
    Put(heroGeometry,0x24,heroNear);
    lease.confirmed=true;

    Put(parentGeometry,0,identity);
    Put(parentGeometry,0x24,zero);
    Put(boid,0x1C,floorOffset);
    Put(boid,0x28,floorOffset);
    sideWall=true;
    pairSelfHit=true;
    float blockedPoint[]{0,80,40};
    const auto beforeBlockedPlacement=placements;
    commit(blockedPoint);
    assert(placements==beforeBlockedPlacement&&std::fabs(blockedPoint[1]-groundHeight)<.001f&&blockedPoint[2]==0);
    sideWall=false;

    // A prop/ragdoll surface above the walkable floor must not lift the pair.
    floorProp=true;
    float actualFloor=0;
    assert(PairFloor({0,0,25},groundHeight,groundHeight,actualFloor)&&actualFloor==groundHeight);
    floorProp=false;

    // The native locator can report a valid but unchanged point even while
    // the hero has advanced less than the ordinary projection tolerance.
    const auto beforeStuckMotion=lease.gripMotion;
    const float navStopped[]{0,0,25},navStoppedFloor[]{0,-10,25};
    Put(heroGeometry,0x24,heroNear);
    Put(parentGeometry,0x24,navStopped);Put(boid,0x1C,navStoppedFloor);Put(boid,0x28,navStoppedFloor);
    lease.gripMotion={};
    navigationAccepts=false;
    const PairRoot beforeStopped=ReadPairRoot();
    float smallStep[]{0,0,54.3f};
    assert(!CommitPairPosition(Ptr(actor),identity,smallStep,beforeStopped)&&lease.gripMotion.blockedNavigation);
    pairInputValid=movementValid=true;requestedMovement={0,0,1};movementTick=GetTickCount();
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]==0);
    requestedMovement={0,0,-1};movementTick=GetTickCount();
    ShieldDirection(pairedMovement,nullptr,identity,head,motion,rotation);
    assert(motion[2]>0);
    navigationAccepts=true;pairInputValid=movementValid=false;lease.gripMotion=beforeStuckMotion;
    Put(parentGeometry,0x24,zero);Put(boid,0x1C,floorOffset);Put(boid,0x28,floorOffset);

    lease.releasing=true;
    float releasedPoint[3]{};
    PairOffset(pairedMovement,nullptr,releasedPoint);
    assert(releasedPoint[1]==-80);
    assert(!PlacePair(Ptr(actor),identity,releasedPoint,executable+0x228110));
    lease.releasing=false;
    actor[0x5E2]=0;
    float deadPoint[3]{};
    PairOffset(pairedMovement,nullptr,deadPoint);
    assert(deadPoint[1]==-80);
    actor[0x5E2]=1;
    Put(pairedMovement,0x38,Ptr(actor));
    float foreignPoint[3]{};
    PairOffset(pairedMovement,nullptr,foreignPoint);
    assert(foreignPoint[1]==-80);
    Put(pairedMovement,0x38,Ptr(hero));

    gripFrame.suspended=true;
    gripFrame.tick=GetTickCount()-151;
    lease.hand=1;
    gripFrame.hands[1].position={-.6f,1.2f,.6f};
    float stable[]{0,80,70};
    commit(stable);
    assert(stable[0]==0&&std::fabs(stable[2]-15)<.001f);
    gripFrame.suspended=false;
    for(unsigned i=0;i<12;++i){
        float next[]{0,80,70};
        commit(next);
        assert(std::memcmp(next,stable,sizeof(stable))==0);
    }
    const auto steady=[&](const float point[3]){
        return L::Length(Vector(point)-Vector(stable))<.001f;
    };
    const auto settledPlacements=placements;
    ground=false;
    float noFloor[]{0,80,70};
    commit(noFloor);
    assert(steady(noFloor)&&placements==settledPlacements);
    ground=true;
    groundHeight+=250;
    float highFloor[]{0,80,70};
    commit(highFloor);
    assert(steady(highFloor)&&placements==settledPlacements);
    groundHeight-=250;

    const float oldFloor=groundHeight;
    const float rootOffset=lease.floorOffset;
    groundSlopeX=.2f;
    groundSlopeZ=.25f;
    navigationSideSnap=10;
    float sloped[]{0,80,71};
    commit(sloped);
    assert(std::fabs(sloped[0]-10)<.001f&&std::fabs(sloped[2]-16)<.001f);
    const float slopeFloor=oldFloor+2.f+4.f;
    assert(ReadMemory(Ptr(parentGeometry)+0x24,placedRoot)&&std::fabs(placedRoot[1]-slopeFloor-rootOffset)<.001f);
    assert(std::fabs(sloped[1]-slopeFloor)<.001f);
    navigationSideSnap=groundSlopeX=groundSlopeZ=0;
    groundHeight+=25;
    navigationFloorSnap=-25;
    float stepped[]{0,80,71};
    commit(stepped);
    assert(ReadMemory(Ptr(parentGeometry)+0x24,placedRoot)&&std::fabs(placedRoot[1]-groundHeight-rootOffset)<.001f);
    assert(std::fabs(stepped[1]-groundHeight)<.001f);
    float navFloor=0;
    assert(ReadMemory(Ptr(boid)+0x20,navFloor)&&std::fabs(navFloor-groundHeight)<.001f);
    groundHeight=oldFloor;
    navigationFloorSnap=0;
    float descended[]{0,80,72};
    commit(descended);
    assert(ReadMemory(Ptr(parentGeometry)+0x24,placedRoot)&&std::fabs(placedRoot[1]-groundHeight-rootOffset)<.001f);
    assert(std::fabs(descended[1]-groundHeight)<.001f);
    lease.floorReady=false;
    const float sunk[]{0,groundHeight-15,0};
    const float onFloor[]{0,groundHeight,0};
    Put(parentGeometry,0x24,sunk);
    Put(boid,0x1C,onFloor);
    float corrected[]{0,80,55};
    commit(corrected);
    assert(lease.floorOffset==0&&std::fabs(corrected[1]-groundHeight)<.001f);
    lease.hand=0;

    for(unsigned i=0;i<6;++i)Put(exe,0x402CFC+i*4,static_cast<unsigned short>(100+i));
    pairInputValid=movementValid=true;
    movementTick=GetTickCount();
    pairStepClip=-1;
    assert(StepClip(Ptr(actor),102,executable+0x227FED)==102);
    pairStepClip=0;
    assert(StepClip(Ptr(actor),102,executable+0x227FED)==100);
    pairStepClip=2;
    requestedMovement={1,0,.1f};
    assert(StepClip(Ptr(actor),100,executable+0x227FED)==102);
    assert(StepClip(Ptr(actor),102,executable+0x110000)==102);
    assert(StepClip(Ptr(hero),102,executable+0x227FED)==102);
    assert(StepClip(Ptr(actor),55,executable+0x227FED)==55);
    pairInputValid=movementValid=false;
    requestedTurn=0;

    // Simulate HumanShield::Terminate after the captor takes a hit. Retain
    // grip ownership, hold the live NPC safely, then use the verified regrab
    // path once the native action queue accepts control again.
    Put(parentGeometry,0x24,zero);Put(boid,0x1C,zero);Put(boid,0x28,zero);
    for(unsigned owner:{0u,1u}){
        lease.hand=owner;lease.confirmed=true;lease.recoveryTick=0;
        gripFrame.gameplay=gripFrame.focused=true;gripFrame.tick=now;
        gripFrame.hands[owner].down=true;Put(hero,0x1050,std::uintptr_t(0));actor[0x9D9]&=~4;
        Put(nativeManager,4,std::uintptr_t(0));float hpBefore=0;ReadMemory(Ptr(actor)+0x928,hpBefore);
        assert(native.Read(a)&&waiting.actor.ref==a.ref&&waiting.preparing&&lease.signalled);
        ActorFrame(actor,nullptr);ActorFrame(actor,nullptr);now+=500;gripFrame.tick=now;
        assert(native.Read(a)&&!waiting.actor.ref&&lease.signalled);
        Put(hero,0x1050,Ptr(actor));actor[0x9D9]|=4;Put(nativeManager,4,std::uintptr_t(0));
        assert(native.Read(a)&&lease.confirmed&&NativeOwned());
        float hpAfter=0;assert(ReadMemory(Ptr(actor)+0x928,hpAfter)&&hpAfter==hpBefore&&!delayedStun);
    }
    Put(hero,0x1050,std::uintptr_t(0));actor[0x9D9]&=~4;
    native.End(a);assert(ReadMemory(Ptr(boid)+0x34,factor)&&factor==1); // Avoidance restored after held/recovery.
    assert(!releaseTicket.hero&&waiting.actor.ref==a.ref&&waiting.crouched);
    EndWaiting(false,false);
    releaseTicket={a,player,0,now};
    // Short tap: entry Execute has attached the victim, but its completion
    // callback has not yet set B64:2000 or removed the Grab action.
    const auto cleanupsBeforeEntry=nativeCleanups;
    Put(hero,0x1050,Ptr(actor));Put(nativeManager,4,Ptr(grabAction));
    ServiceRelease();assert(releaseTicket.hero==player&&nativeCleanups==cleanupsBeforeEntry);
    now+=60;ServiceRelease();assert(releaseTicket.hero==player&&nativeCleanups==cleanupsBeforeEntry);
    ShieldMovement(movement,nullptr);assert(ReadMemory(Ptr(movement)+0x64,speed)&&speed==.3f); // Empty right hand is safe during the pending tap release too.
    Put(hero,0xB64,0x2000u);Put(nativeManager,4,std::uintptr_t(0));
    ServiceRelease();unsigned holdFlags=99;assert(ReadMemory(Ptr(hero)+0xB64,holdFlags));
    assert(!releaseTicket.hero&&!knockoutAnimations&&!(holdFlags&0x2000u));
    // Recovery can leave a valid Release action current but never Execute it.
    actor[0x5E2]=1;Put(actor,0x928,75.f);Put(hero,0x1050,Ptr(actor));actor[0x9D9]|=4;
    releaseTicket={a,player,0,now};deferRelease=true;ServiceRelease();assert(releaseTicket.action);
    const auto watchdogCleanups=nativeCleanups;now+=1600;ServiceRelease();
    assert(!releaseTicket.hero&&nativeCleanups==watchdogCleanups+1&&actor[0x5E2]==1);
    Put(nativeManager,4,std::uintptr_t(0));deferRelease=false;EndWaiting(false,false);
    // A release that does not belong to this grip keeps the original behavior.
    assert(ReleaseExecute(freeAction,nullptr)&&knockoutAnimations==1);
    Create(hero,NativeHostageAction::Release);ReleaseTerminate(freeAction,nullptr);
    assert(delayedStun&&ends==beforeEnds+1);ActorFrame(actor,nullptr);assert(actor[0x5E2]==2);
    // The ordinary script can still incapacitate NPCs outside a VR grip.

    unsigned char recoveryCamera[0x100]{};
    Put(hero,0xB50,Ptr(recoveryCamera));Put(recoveryCamera,0,executable+0x38D99C);Put(recoveryCamera,0xD0,1);
    recoveryCamera[0x21]=5;hero[0xFF5]=1;hero[0x88]=0;Put(hero,0xB64,0u);Put(hero,0x1050,std::uintptr_t(0));
    Put(nativeManager,4,std::uintptr_t(0));
    const auto recover=[&](){return HostageRecovery::ClearForced(executable,Ptr(hero),[](auto at,auto& v){return ReadMemory(at,v);},[](auto at,const auto& v){return WriteMemory(at,v);});};
    assert(recover()&&hero[0xFF5]==0);
    hero[0xFF5]=1;Put(nativeManager,4,Ptr(freeAction));assert(!recover()&&hero[0xFF5]==1); // Never enter FPS during release animation.
    Put(freeAction,4,0u);assert(recover()); // The real engine retains a default action object with ID zero.
    hero[0xFF5]=1;Put(hero,0x1050,Ptr(actor));assert(!recover());
    Put(hero,0x1050,std::uintptr_t(0));hero[0x88]=1;assert(!recover());hero[0x88]=0;
    Put(recoveryCamera,0xD0,8);assert(!recover()); // Scripted scenes remain native.
    // The native movement or queued release can disappear while a dead NPC
    // is still linked, leaving one saved first-person strategy on the stack.
    setShieldTarget=ClearShieldTarget;leaveForcedCamera=LeaveForcedCamera;
    const auto noKills=knockoutAnimations,noStuns=ends,noSurrenders=current.peacefulReleases;
    const auto fatalStart=[&]{
        Put(recoveryCamera,0xD0,2);Put(recoveryCamera,0xD4,0);Put(recoveryCamera,0xC4,static_cast<unsigned char>(1));
        hero[0xFF5]=0;hero[0x104D]=1;hero[0x88]=0;
        Put(hero,0x1050,std::uintptr_t(0));Put(nativeManager,4,std::uintptr_t(0));
        actor[0x5E2]=1;Put(actor,0x928,75.f);
        assert(native.Begin(a,0)&&lease.releaseCamera==Ptr(recoveryCamera));
        Put(recoveryCamera,0xD0,1);Put(recoveryCamera,0xD4,2);
        Put(recoveryCamera,0x98,Ptr(bones));Put(recoveryCamera,0xA4,Ptr(bones));
        Put(hero,0x654,Ptr(primaryMovement));Put(hero,0x5F4,Ptr(movement));
        hero[0xFF5]=1;hero[0x104D]=0;
        Put(hero,0x1050,Ptr(actor));Put(hero,0xB64,0x2400u);actor[0x9D9]|=4;
        Put(nativeManager,4,std::uintptr_t(0));
        assert(native.Read(a)&&lease.confirmed);
        Put(actor,0x928,-35.f);
    };
    fatalStart();native.End(a);ServiceRelease();ServiceRelease();
    std::uintptr_t fatalLink=99;assert(ReadMemory(Ptr(hero)+0x1050,fatalLink)&&!fatalLink);
    assert(ReadMemory(Ptr(hero)+0xB64,holdFlags)&&holdFlags==0x400u);
    assert(!releaseTicket.hero&&!waiting.actor.ref&&fatalDetaches==1&&fatalCameraLeaves==1&&
           !hero[0xFF5]&&hero[0x104D]);
    int cameraMode=0;assert(ReadMemory(Ptr(recoveryCamera)+0xD0,cameraMode)&&cameraMode==2);

    // Let the native movement remove its own camera when it already took over.
    fatalStart();Put(hero,0x654,Ptr(movement));native.End(a);
    assert(releaseTicket.fatal&&fatalDetaches==2&&fatalCameraLeaves==1);
    Put(hero,0x654,Ptr(primaryMovement));LeaveForcedCamera(hero);
    Put(recoveryCamera,0x98,Ptr(lookup));Put(recoveryCamera,0xA0,Ptr(lookup));ServiceRelease();
    assert(!releaseTicket.hero&&fatalCameraLeaves==2);

    // The exact queue-owned release may terminate twice. Never replay its
    // cleanup, stun the corpse, or pop the camera while the action owns it.
    fatalStart();Create(hero,NativeHostageAction::Release);Put(nativeManager,4,Ptr(freeAction));
    native.End(a);assert(releaseTicket.fatal);
    const auto fatalCleanups=nativeCleanups;
    assert(!ReleaseExecute(freeAction,nullptr));ReleaseTerminate(freeAction,nullptr);ReleaseTerminate(freeAction,nullptr);
    assert(nativeCleanups==fatalCleanups+1&&fatalCameraLeaves==2);
    Put(nativeManager,4,std::uintptr_t(0));ServiceRelease();assert(!releaseTicket.hero&&fatalCameraLeaves==3);

    fatalStart();
    const auto beforeUnconscious=fatalCameraLeaves;
    actor[0x5E2]=2;Put(actor,0x928,19.f);
    assert(IncapacitatedVictim(a));
    native.End(a);ServiceRelease();
    float healthAfterKnockout=0;
    assert(!releaseTicket.hero&&!waiting.actor.ref&&fatalCameraLeaves==beforeUnconscious+1&&
           ReadMemory(Ptr(actor)+0x928,healthAfterKnockout)&&healthAfterKnockout==19.f&&actor[0x5E2]==2);
    // A cinematic and a replacement link both retain their native ownership.
    fatalStart();hero[0x88]=1;native.End(a);
    assert(ReadMemory(Ptr(hero)+0x1050,fatalLink)&&fatalLink==Ptr(actor)&&fatalCameraLeaves==4);
    hero[0x88]=0;Put(hero,0x1050,Ptr(bones));ServiceRelease();
    assert(!releaseTicket.hero&&ReadMemory(Ptr(hero)+0x1050,fatalLink)&&fatalLink==Ptr(bones)&&fatalCameraLeaves==4);
    assert(knockoutAnimations==noKills&&ends==noStuns&&current.peacefulReleases==noSurrenders);

    actor[0x5E2]=1;Put(actor,0x928,75.f);Put(hero,0x1050,std::uintptr_t(0));actor[0x9D9]&=~4;
    Put(nativeManager,4,std::uintptr_t(0));instantGrip=true;deferEntry=false;const auto legacyStarts=nativeStarts;
    for(int owner:{0,1}){
        assert(native.Begin(a,owner)&&lease.hand==static_cast<unsigned>(owner)&&NativeOwned());
        assert(nativeStarts==legacyStarts); // Both hands use the exact native factory without preliminary stow.
        Put(nativeManager,4,std::uintptr_t(0));actor[0x9D9]|=4;assert(native.Read(a));Put(hero,0xB64,0x2000u);native.End(a);ServiceRelease();
        EndWaiting(false,false);Put(nativeManager,4,std::uintptr_t(0));
    }
    VirtualFree(exe,0,MEM_RELEASE);std::puts("Native hostage: standalone shield, no paired entry/exit, impact forwarding and lethal damage, queued native damage/death, release perception and grounded movement PASS");
}
