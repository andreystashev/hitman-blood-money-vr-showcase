// Exercise the real native adapter against an isolated x86 engine fixture.
// Absolute addresses, virtual slots and calling conventions stay production.
#include "native_magazine.cpp"
#include "cylinder_rounds.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
namespace {
unsigned char weapon[0x1C0]{},templ[0x400]{},control[0x70]{},container[0x70]{},locator[0x70]{},mesh[0xA0]{},clone[0xA0]{},baseGeom[0x70]{},body[0x100]{};
unsigned char ground[0xA0]{},cloneBase[0x70]{},modifier[0x40]{},cloneModifier[0x40]{},animation[0x298]{},primitive[0xA4]{};
unsigned char property[0x14]{},boneData[0x50]{};
unsigned char shellControl[0x70]{};
unsigned char submeshes[4][0x40]{};std::uint32_t objectTable[4]{};unsigned casingSpawns=0;
bool spawnCasingAllocates=true;
WeaponParts::Definition definitions[15]{};WeaponParts::Bone rest[15]{};unsigned hiddenMask=0;
unsigned char sys[0xC0]{},engine[0x100]{},scene[0x70]{};
std::uintptr_t pool[1]{},image=0;bool active=false,hidden=true,bodyCreated=false,deleted=false,allowClone=true;
unsigned duplicates=0,velocities=0,initializations=0,bodyDisables=0;
unsigned refreshes=0,nextCarrier=0;float expectedVertical=0;
bool dynamic=false,autoRoom=false,particlesReady=false;
unsigned char initializedPhase=5;
bool initSucceeds=true;
unsigned disabledClassCalls=0;
// Unmodified, position-independent x86 DuplicateInit from the supported EXE.
// It calls the source's Duplicate, then the clone's SetMatPos and DoInit.
constexpr char duplicateInitCode[]=
    "8b5424148b0156528b542418528b54241052ff90900100008bf085f675045ec21400"
    "8b4c240c85c974148b44241085c0740c8b1650518bceff92940000008b068bceff5040"
    "f6d81bc023c65ec21400";
// Actual retail SetPrim: it updates the primitive and bounds but never
// produces a bool. Tagged VirtualAlloc handles have AL=0 on this path.
constexpr char setPrimCode[]=
    "8b442404568bf1578b7e6885ff894668744d66837e580074468b4e6085c9750e"
    "8b0d94b697003b0de02a9700eb158b11ff52348b15e42a97008b0de02a970023c23bc1"
    "0f94c084c07515a1200882008b887c0900008b115756ff9238010000"
    "397e687407814e3c000010005f5ec20400";
constexpr char ownerDrawCode[]="8a44240484c0740f6a006800002000e86cf9ffffc2040068000020006a00e85df9ffffc20400";
constexpr char baseControlCode[]="8a44240484c074098b8164010000c204008b8168010000c20400";
unsigned char occlusionGeometry[0x70]{};bool occlusionHit=false;float occlusionFraction=.5f;unsigned occlusionQueries=0;
bool __thiscall RayQuery(void* object,void* ray,int flag,int mask,int ignore,bool polygon,bool closest){
    assert(object==scene&&!flag&&mask==0x16&&ignore==-1&&polygon&&closest);++occlusionQueries;
    unsigned bits=0;std::memcpy(&bits,occlusionGeometry+0x3C,4);assert(!(bits&0x16u));
    std::memcpy(static_cast<unsigned char*>(ray)+0x24,&occlusionFraction,4);return occlusionHit;
}
ReloadGame::Transform pose{};
template<class T>void Put(void* object,unsigned offset,T value){std::memcpy(static_cast<unsigned char*>(object)+offset,&value,sizeof(value));}
void Jump(unsigned rva,const void* function){auto* p=reinterpret_cast<unsigned char*>(image+rva);p[0]=0xE9;
    const auto delta=std::uint32_t(reinterpret_cast<std::uintptr_t>(function)-(image+rva+5));std::memcpy(p+1,&delta,4);}
int __cdecl ItemType(void*){return 65;}
void* __cdecl Resolve(std::uint32_t ref){return ref==1?weapon:ref==2?templ:ref==3&&!deleted?clone:nullptr;}
std::uint32_t __thiscall Ref(void* object){assert(object==clone);return 3;}
std::uintptr_t __thiscall GetControl(void* object,bool){assert(object==templ);return reinterpret_cast<std::uintptr_t>(control);}
void __thiscall SpawnCasing(void* object,const float* basis,const float* position,const float* direction,void* gun,bool sixShooter){
    assert(object==shellControl&&gun==weapon&&!sixShooter&&basis&&position[1]==150);
    assert(direction[0]==-1.f&&direction[1]==-.2f&&direction[2]==-.3f);
    if(spawnCasingAllocates){
        unsigned short available=0;
        std::memcpy(&available,shellControl+0x4E,sizeof(available));
        Put(shellControl,0x4E,static_cast<unsigned short>(available-1));
        ++casingSpawns;
    }
}
void* __thiscall Duplicate(void* object,void* parent,const char* name,bool recursive){
    const bool cartridge=!std::strcmp(name,"VR_ReloadCartridge");
    assert((object==mesh||object==ground)&&parent==scene&&
        (cartridge?!recursive:recursive&&!std::strcmp(name,"VR_ReloadMagazine")));
    ++duplicates;if(!allowClone)return nullptr;std::memcpy(clone,object,sizeof(mesh));
    if(object==ground||cartridge||NativeMagazine::weaponParts){std::uintptr_t sourceBase=0;std::memcpy(&sourceBase,static_cast<unsigned char*>(object)+4,4);
        std::memcpy(cloneBase,reinterpret_cast<void*>(sourceBase),sizeof(baseGeom));Put(clone,4,reinterpret_cast<std::uintptr_t>(cloneBase));Put(clone,0x84,reinterpret_cast<std::uintptr_t>(cloneModifier));}
    clone[0xE]=1;deleted=false;active=false;hidden=true;disabledClassCalls=0;pose={};return clone;}
void __thiscall Set(void* object,const float* basis,const float* position){assert(object==clone);pose.valid=true;
    std::memcpy(pose.basis,basis,36);std::memcpy(pose.position,position,12);}
void __thiscall Get(void* object,float* basis,float* position){assert(object==clone);
    std::memcpy(basis,pose.basis,36);std::memcpy(position,pose.position,12);}
bool __thiscall Init(void* object){assert(object==clone&&clone[0xE]==1&&pose.valid&&pose.position[1]==150);
    ++initializations;if(!initSucceeds){deleted=true;return false;}clone[0xE]=initializedPhase;return true;}
void __thiscall Activate(void* object){assert(object==clone&&clone[0xE]==5);
    if(NativeMagazine::weaponParts){unsigned flags=0;std::memcpy(&flags,cloneBase+0x3C,4);assert(!(flags&0x2024ffu)&&disabledClassCalls==16);}
    active=true;}
void* carriedDisplayFixture=nullptr;
void __thiscall SetControl(void* base,unsigned add,unsigned remove){
    if(base==occlusionGeometry||base==carriedDisplayFixture){
        auto* geometry=static_cast<unsigned char*>(base);
        unsigned bits=0;std::memcpy(&bits,geometry+0x3C,4);Put(geometry,0x3C,(bits|add)&~remove);return;
    }
assert(base==cloneBase&&
    ((add==0&&(remove==0x200000u||remove==0xffu||remove==0x24ffu))||(add==1&&remove==0)));
    unsigned flags=0;std::memcpy(&flags,cloneBase+0x3C,4);Put(cloneBase,0x3C,(flags|add)&~remove);}
void __thiscall DisableClass(void* object,unsigned bits){assert(object==clone&&bits==16);disabledClassCalls=bits;}
void __thiscall Hide(void* object,bool value){assert(object==clone);hidden=value;}
void __thiscall HidePart(void* object,unsigned index,bool hide){assert(object==clone&&index>0&&index<15);
    if(hide)hiddenMask|=1u<<index;else hiddenMask&=~(1u<<index);}
void __thiscall Dynamic(void* object,bool value){assert(object==clone&&value);dynamic=true;}
void __thiscall AutoRoom(void* object,bool value){assert(object==clone&&value);autoRoom=true;}
void __thiscall Command(void* object,unsigned id,void* data,void* sender){
    assert(object==clone&&id==55&&!data&&!sender&&bodyCreated&&dynamic&&autoRoom);particlesReady=true;body[0xE8]|=2;}
void __thiscall Delete(void* object){assert(object==clone);deleted=true;}
void __thiscall DisableBody(void* object){assert(object==body);++bodyDisables;body[0xE8]&=~2u;}
void __thiscall RefreshCarrier(void* object){assert(object==body);++refreshes;Put(body,0xEC,nextCarrier);}
std::uintptr_t __thiscall Find(void* object,const char* name){assert(object==clone&&std::strcmp(name,"QRigidBody")==0);
    return bodyCreated?reinterpret_cast<std::uintptr_t>(body):0;}
std::uintptr_t __thiscall Add(void* object,const char* name){assert(object==clone&&std::strcmp(name,"ZGEOM_QRigidBody")==0);
    Put(body,0x24,reinterpret_cast<std::uintptr_t>(object));
    if(NativeMagazine::weaponParts){float vertices[24]{};unsigned count=0;
        assert(NativeMagazine::CollisionVertices(reinterpret_cast<std::uintptr_t>(body),vertices,count)&&count==8);
        unsigned clip=0;std::memcpy(&clip,weapon+0x10C,4);
        // Setup2 receives a bounded eight-corner hull, never the native
        // rigid-bone mesh reader that crashed inside GetVertices in .64.
        assert(std::fabs((vertices[7]-vertices[1])-2*definitions[clip].size[1])<.001f);
    }
    bodyCreated=true;body[0xE8]=25;return reinterpret_cast<std::uintptr_t>(body);}
void __thiscall Velocity(void* object,const float* packet){assert(object==body&&particlesReady);++velocities;
    assert(std::fabs(packet[18]-(pose.position[0]-.16f))<.0001f&&packet[21]==pose.position[0]);
    assert(std::fabs((packet[22]-packet[19])-expectedVertical)<.0001f);}
void Method(unsigned offset,unsigned rva,const void* function){Put(reinterpret_cast<void*>(image+0x360000),offset,image+rva);Jump(rva,function);}
}
int main(){
    static_assert(sizeof(void*)==4);
    image=reinterpret_cast<std::uintptr_t>(VirtualAlloc(nullptr,0x600000,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(image);
    assert(!NativeMagazine::Initialize(image));
    for(const auto& prefix:NativeMagazine::prefixes){const auto n=std::strlen(prefix.bytes)/2;auto* p=reinterpret_cast<unsigned char*>(image+prefix.rva);
        for(unsigned i=0;i<n;++i)p[i]=static_cast<unsigned char>((NativeMagazine::Nibble(prefix.bytes[i*2])<<4)|NativeMagazine::Nibble(prefix.bytes[i*2+1]));}
    assert(NativeMagazine::Initialize(image));
    auto* nativeInit=reinterpret_cast<unsigned char*>(image+0xE6670);
    for(unsigned i=0;duplicateInitCode[i*2];++i)nativeInit[i]=static_cast<unsigned char>(
        (NativeMagazine::Nibble(duplicateInitCode[i*2])<<4)|NativeMagazine::Nibble(duplicateInitCode[i*2+1]));
    Jump(0x2186E0,reinterpret_cast<void*>(&ItemType));
    Jump(0xE5BE0,reinterpret_cast<void*>(&Resolve));Jump(0xE5BC0,reinterpret_cast<void*>(&Ref));
    for(unsigned i=0;baseControlCode[i*2];++i)reinterpret_cast<unsigned char*>(image+0x2493B0)[i]=static_cast<unsigned char>(
        (NativeMagazine::Nibble(baseControlCode[i*2])<<4)|NativeMagazine::Nibble(baseControlCode[i*2+1]));
    Jump(0x24C1D0,reinterpret_cast<void*>(&GetControl)); // Retail override wrongly returns a magazine for false too.
    Jump(0xE69A0,reinterpret_cast<void*>(&Set));Jump(0xE6990,reinterpret_cast<void*>(&Get));Jump(0xE5D20,reinterpret_cast<void*>(&Delete));
    Jump(0x1743F0,reinterpret_cast<void*>(&RefreshCarrier));
    Jump(0x174340,reinterpret_cast<void*>(&Velocity));
    Jump(0x1741A0,reinterpret_cast<void*>(&DisableBody));
    Jump(0xE5E50,reinterpret_cast<void*>(&Dynamic));Jump(0xE5E60,reinterpret_cast<void*>(&AutoRoom));
    Jump(0x115DE0,reinterpret_cast<void*>(&HidePart));
    for(unsigned i=0;setPrimCode[i*2];++i)reinterpret_cast<unsigned char*>(image+0x31DB0)[i]=static_cast<unsigned char>(
        (NativeMagazine::Nibble(setPrimCode[i*2])<<4)|NativeMagazine::Nibble(setPrimCode[i*2+1]));
    Jump(0x24CED0,reinterpret_cast<void*>(&SpawnCasing));
    for(unsigned i=0;ownerDrawCode[i*2];++i)reinterpret_cast<unsigned char*>(image+0x34640)[i]=static_cast<unsigned char>(
        (NativeMagazine::Nibble(ownerDrawCode[i*2])<<4)|NativeMagazine::Nibble(ownerDrawCode[i*2+1]));
    Jump(0x33FC0,reinterpret_cast<void*>(&SetControl));
    Method(0x9C,0x2000,reinterpret_cast<void*>(&Set));Method(0x190,0x2020,reinterpret_cast<void*>(&Duplicate));
    Put(reinterpret_cast<void*>(image+0x360000),0x194,image+0xE6670);
    Method(0x94,0x20C0,reinterpret_cast<void*>(&Set));Method(0x40,0x20E0,reinterpret_cast<void*>(&Init));
    Method(0x5C,0x2040,reinterpret_cast<void*>(&Activate));Method(0xB0,0x2060,reinterpret_cast<void*>(&Hide));
    Method(0x100,0x2080,reinterpret_cast<void*>(&Find));Method(0x108,0x20A0,reinterpret_cast<void*>(&Add));
    Method(0x130,0x2100,reinterpret_cast<void*>(&Command));
    Method(0x114,0x2120,reinterpret_cast<void*>(&DisableClass));
    Put(reinterpret_cast<void*>(image),0x420820,reinterpret_cast<std::uintptr_t>(sys));Put(sys,0xB8,reinterpret_cast<std::uintptr_t>(engine));
    Put(engine,0x90,reinterpret_cast<std::uintptr_t>(scene));Put(weapon,0x50,std::uint32_t(2));
    Put(templ,0,image+0x370000);Put(reinterpret_cast<void*>(image+0x370000),0x338,image+0x2493B0);
    Put(templ,0x164,reinterpret_cast<std::uintptr_t>(control));Put(templ,0x168,reinterpret_cast<std::uintptr_t>(shellControl));
    Put(shellControl,0x4C,std::uint16_t(1));
    for(auto* object:{container,mesh}){Put(object,0,image+0x360000);Put(object,4,reinterpret_cast<std::uintptr_t>(baseGeom));}
    Put(control,0x4C,std::uint16_t(1));pool[0]=reinterpret_cast<std::uintptr_t>(container);Put(control,0x64,reinterpret_cast<std::uintptr_t>(pool));
    Put(shellControl,0x64,reinterpret_cast<std::uintptr_t>(pool));
    Put(control,0x58,std::uint16_t(55));
    Put(container,0x3C,reinterpret_cast<std::uintptr_t>(locator));Put(locator,0x60,reinterpret_cast<std::uintptr_t>(mesh));
    Put(body,0,image+0x381D24);FlushInstructionCache(GetCurrentProcess(),reinterpret_cast<void*>(image),0x440000);
    ReloadGame::Context c;c.weaponType=2;c.weaponRef=1;c.weapon=reinterpret_cast<std::uintptr_t>(weapon);
    assert(NativeMagazine::Available(c));c.weaponType=17;assert(!NativeMagazine::Available(c));c.weaponType=2;
    NativeMagazine::Model model;ReloadGame::Transform target;target.valid=true;target.basis[0]=target.basis[4]=target.basis[8]=1;target.position[1]=150;
    allowClone=false;assert(!NativeMagazine::Create(c,target,model)&&!model.ref);allowClone=true;
    initSucceeds=false;assert(!NativeMagazine::Create(c,target,model)&&!model.ref&&!active&&deleted);initSucceeds=true;
    initializedPhase=4;assert(!NativeMagazine::Create(c,target,model)&&!model.ref&&!active&&deleted);initializedPhase=5;
    Put(baseGeom,0x30,7.f);Put(baseGeom,0x34,-2.f);Put(baseGeom,0x38,11.f);
    Put(baseGeom,0x40,1.2f);Put(baseGeom,0x44,4.5f);Put(baseGeom,0x48,1.8f);
    assert(NativeMagazine::Create(c,target,model)&&model.object==reinterpret_cast<std::uintptr_t>(clone)&&active&&!hidden);
    assert(model.center[0]==7&&model.halfExtents[1]==4.5f);
    assert(!bodyCreated&&NativeMagazine::Suspend(model)); // Fresh pocket spare follows before its first drop.
    assert(initializations==3&&clone[0xE]==5); // Required before queuing any native updates.
    assert(NativeMagazine::Current(model));ReloadGame::Transform read;assert(NativeMagazine::Pose(model,read)&&read.position[1]==150);
    assert(NativeMagazine::PrepareDrop(model)&&!particlesReady&&!velocities&&!(body[0xE8]&8));
    body[0xF0]=123; // Native DoNotAddSoundEvent must never be used as activation.
    const float velocity[]{10,0,0};assert(NativeMagazine::Drop(model,velocity)&&velocities==1&&body[0xF0]==123);
    assert(!GetModuleHandleW(L"BloodMoneyHands.dll")); // Old/no hands module is an optional safe fallback.
    assert(!NativeMagazine::RegisterThrow(model,123)&&NativeMagazine::Current(model)&&velocities==1);
    assert(!NativeMagazine::RegisterThrow(model,0));
    assert(NativeMagazine::Suspend(model)&&body[0xF0]==123&&NativeMagazine::Current(model));
    const auto disabled=bodyDisables;assert(NativeMagazine::Suspend(model)&&bodyDisables==disabled);
    // Pivot offsets rotate with Glacier's reversed X/Z basis. Visual center
    // round-trips while the rigid body receives the original root transform.
    model.center[0]=7;model.center[1]=-2;model.center[2]=11;
    assert(NativeMagazine::Move(model,target));
    assert(pose.position[0]==-11&&pose.position[1]==152&&pose.position[2]==-7);
    assert(NativeMagazine::Pose(model,read)&&read.position[0]==0&&read.position[1]==150&&read.position[2]==0);
    assert(NativeMagazine::Drop(model,velocity)&&velocities==2);
    for(float direction:{-1.f,1.f})for(bool attached:{false,true}){
        auto& carrier=ElevatorTransport::current;carrier.Update({7,0x1234,{0,0,0}},1,100);carrier.velocity[1]=direction;
        nextCarrier=attached?7:0;Put(body,0xEC,attached?0u:7u); // Deliberately stale membership must be refreshed.
        const float worldVelocity[]{10,(2.f+direction)*100,0};expectedVertical=(2.f+(attached?0:direction))*100*.016f;
        const auto before=refreshes;assert(NativeMagazine::Drop(model,worldVelocity)&&refreshes==before+1);
    }
    ElevatorTransport::current.Reset();nextCarrier=0;expectedVertical=0;
    Put(engine,0x90,std::uintptr_t(0));assert(!NativeMagazine::Move(model,target)&&!NativeMagazine::Current(model));
    Put(engine,0x90,reinterpret_cast<std::uintptr_t>(scene));assert(NativeMagazine::Destroy(model)&&deleted&&!model.ref);
    Put(reinterpret_cast<void*>(image+0x370000),0x338,image+0x24C1D0);assert(NativeMagazine::Available(c));
    assert(duplicates==4);
    // Exact upgraded magazine: clone Ground01's native primitive/materials,
    // select the engine's active clip index and hide all other weapon parts.
    Put(ground,0,image+0x360000);Put(ground,4,reinterpret_cast<std::uintptr_t>(baseGeom));
    Put(baseGeom,0x3C,0x339082u); // The live held pistol's ZCOWNERDRAW flags.
    Put(ground,0x6C,reinterpret_cast<std::uintptr_t>(animation));Put(ground,0x84,reinterpret_cast<std::uintptr_t>(modifier));
    Put(modifier,0x10,std::uint16_t(15));Put(cloneModifier,0x10,std::uint16_t(15));Put(animation,0x1FC,15u);
    Put(baseGeom,0x68,std::uint32_t(reinterpret_cast<std::uintptr_t>(primitive)|0x80000000u));Put(primitive,2,std::uint16_t(1));
    Put(primitive,0x90,std::uint32_t(reinterpret_cast<std::uintptr_t>(definitions)|0x80000000u));
    Put(primitive,0x88,std::uint32_t(reinterpret_cast<std::uintptr_t>(rest)|0x80000000u));
    std::strcpy(definitions[1].name,"w_bone_frame");std::strcpy(definitions[2].name,"w_bone_clip");
    std::strcpy(definitions[4].name,"w_bone_slide");std::strcpy(definitions[5].name,"w_bone_clip_large");std::strcpy(definitions[6].name,"w_bone_longslide");
    definitions[2].id=159;definitions[5].id=166;
    for(unsigned index:{2u,5u}){rest[index].basis[0]=rest[index].basis[4]=1;rest[index].basis[8]=-1;
        rest[index].position[0]=9;rest[index].position[1]=7;
        definitions[index].size[0]=1;definitions[index].size[1]=index==5?11.5f:6.3f;definitions[index].size[2]=4;
        definitions[index].center[1]=index==5?-10.7f:-5.5f;}
    c.weaponGeometry=reinterpret_cast<std::uintptr_t>(ground);Put(weapon,0x10C,5u);NativeMagazine::UseWeaponParts(true);
    assert(NativeMagazine::Available(c));NativeMagazine::Model description{};assert(NativeMagazine::Describe(c,description)&&description.weaponPart);
    assert(std::fabs(description.center[1]+3.7f)<.001f&&description.halfExtents[1]==11.5f);
    Put(primitive,2,std::uint16_t(7));primitive[0xC]=5;
    Put(primitive,0x10,std::uint32_t(reinterpret_cast<std::uintptr_t>(property)|0x80000000u));
    Put(property,4,std::uint32_t(reinterpret_cast<std::uintptr_t>(boneData)|0x80000000u));
    Put(boneData,4,std::uint32_t(reinterpret_cast<std::uintptr_t>(definitions)|0x80000000u));
    Put(boneData,8,std::uint32_t(reinterpret_cast<std::uintptr_t>(rest)|0x80000000u));
    for(unsigned i=0;i<4;++i){objectTable[i]=std::uint32_t(reinterpret_cast<std::uintptr_t>(submeshes[i]))|0x80000000u;
        Put(submeshes[i],0x3C,i==0?2u:i==3?1u:5u);Put(submeshes[i],0x12,std::uint16_t(0x1234+i));}
    Put(primitive,0x14,4u);Put(primitive,0x18,std::uint32_t(reinterpret_cast<std::uintptr_t>(objectTable))|0x80000000u);
    unsigned char originalHeader[0x3C];std::memcpy(originalHeader,primitive,sizeof(originalHeader));
    assert(NativeMagazine::Create(c,target,model)&&model.weaponPart&&model.halfExtents[1]==11.5f);
    assert(!hiddenMask&&!std::memcmp(originalHeader,primitive,sizeof(originalHeader)));
    assert(!NativeMagazine::PrepareDrop(model)); // No hook means no unsafe native setup.
    NativeMagazine::SetPhysicsBridgeReady(true);bodyCreated=false;
    assert(NativeMagazine::PrepareDrop(model));
    // Activation may restore gun collision bits. They must stay disabled even
    // on the persistent floor model; the independent eight-corner body stays active.
    Put(cloneBase,0x3C,0x139082u);assert(NativeMagazine::Drop(model,velocity));
    unsigned cloneFlags=0,sourceFlags=0;std::memcpy(&cloneFlags,cloneBase+0x3C,4);std::memcpy(&sourceFlags,baseGeom+0x3C,4);
    assert(!(cloneFlags&0xffu)&&sourceFlags==0x339082u&&body[0xF0]==0&&(body[0xE8]&0x10));
    // Retain native suppression inside elevators even for our own clone.
    nextCarrier=123;Put(body,0xEC,123u);body[0xF0]=1;assert(NativeMagazine::Drop(model,velocity)&&body[0xF0]==1);
    nextCarrier=0;Put(body,0xEC,0u);
    std::uint32_t clipHandle=0;std::memcpy(&clipHandle,cloneBase+0x68,4);assert((clipHandle&0x80000000u)&&!(clipHandle&255));
    unsigned clipCount=0;std::memcpy(&clipCount,reinterpret_cast<void*>((clipHandle&0x7fffffffu)+0x14),4);assert(clipCount==2);
    assert(NativeMagazine::Pose(model,read)&&std::fabs(read.position[1]-150)<.001f);
    assert(NativeMagazine::Destroy(model));Put(weapon,0x10C,2u);hiddenMask=0;
    // The live Silverballer uses a type-7 object header + nested bones property.
    Put(primitive,2,std::uint16_t(7));primitive[0xC]=1;
    Put(primitive,0x10,std::uint32_t(reinterpret_cast<std::uintptr_t>(property)|0x80000000u));
    Put(property,4,std::uint32_t(reinterpret_cast<std::uintptr_t>(boneData)|0x80000000u));
    Put(boneData,4,std::uint32_t(reinterpret_cast<std::uintptr_t>(definitions)|0x80000000u));
    Put(boneData,8,std::uint32_t(reinterpret_cast<std::uintptr_t>(rest)|0x80000000u));
    assert(NativeMagazine::Create(c,target,model)&&model.halfExtents[1]==6.3f&&!hiddenMask);
    std::memcpy(&clipHandle,cloneBase+0x68,4);std::memcpy(&clipCount,reinterpret_cast<void*>((clipHandle&0x7fffffffu)+0x14),4);assert(clipCount==1);
    assert(NativeMagazine::Destroy(model));Put(weapon,0x10C,4u);assert(!NativeMagazine::Available(c));
    Put(weapon,0x10C,2u);Put(weapon,0,image+0x370000);Put(reinterpret_cast<void*>(image+0x370000),0x2D0,image+0x24A850);
    Put(weapon,0x15C,1u);Put(weapon,0x160,166u);
    assert(NativeMagazine::Create(c,target,model)&&model.halfExtents[1]==11.5f);
    float hull[24]{};unsigned hullCount=0;Put(body,0x24,model.object);
    assert(NativeMagazine::CollisionVertices(reinterpret_cast<std::uintptr_t>(body),hull,hullCount)&&hullCount==8);
    assert(std::fabs(hull[7]-hull[1]-23.f)<.001f); // Twice the authored large-magazine half-height.
    hiddenMask=(1u<<2)|(1u<<5);NativeMagazine::Model large{};
    assert(NativeMagazine::Describe(c,large)&&large.halfExtents[1]==11.5f); // Stable while extracted/hidden.
    assert(NativeMagazine::Destroy(model));hullCount=0;
    assert(!NativeMagazine::CollisionVertices(reinterpret_cast<std::uintptr_t>(body),hull,hullCount)&&!hullCount);
    Put(body,0x24,reinterpret_cast<std::uintptr_t>(mesh));
    assert(!NativeMagazine::CollisionVertices(reinterpret_cast<std::uintptr_t>(body),hull,hullCount)); // Unrelated physics is untouched.
    Put(weapon,0x160,159u);assert(NativeMagazine::Describe(c,large)&&large.halfExtents[1]==6.3f);
    Put(weapon,0x15C,2u);Put(weapon,0x160,159u);Put(weapon,0x164,166u);
    WeaponParts::Model pair{};assert(NativeMagazine::Parts(c,pair)&&pair.clipMask==((1u<<2)|(1u<<5))&&!pair.pairedMagazine);
    assert(NativeMagazine::Create(c,target,model)&&!model.fullEffect&&model.halfExtents[1]>=11.5f);
    std::memcpy(&clipHandle,cloneBase+0x68,4);std::memcpy(&clipCount,reinterpret_cast<void*>((clipHandle&0x7fffffffu)+0x14),4);
    assert(clipCount==3&&NativeMagazine::Destroy(model));
    {
        const auto savedDefinition=definitions[5];const auto savedRest=rest[5];
        Put(weapon,0x15C,1u);Put(weapon,0x160,166u);definitions[5]=definitions[2];definitions[5].id=166;
        definitions[5].size[0]=2.8f;rest[5]=rest[2];rest[5].position[2]=1.8f;
        for(const char* name:{"w_bone_clip_double","w_bone_clip_dobble"}){
            std::strcpy(definitions[5].name,name);c.weaponType=6;NativeMagazine::Model doubled{};
            assert(NativeMagazine::Describe(c,doubled)&&doubled.pairedMagazine&&!doubled.fullEffect);
            assert(std::fabs(doubled.feedOffset[2]+1.8f)<.001f&&std::fabs(doubled.alternateFeedOffset[2]-1.8f)<.001f);
            assert(std::fabs(doubled.feedOffset[1]-6.3f)<.001f&&std::fabs(doubled.alternateFeedOffset[1]-6.3f)<.001f);
            Put(weapon,0x15C,2u);Put(weapon,0x160,159u);Put(weapon,0x164,166u);
            assert(NativeMagazine::Describe(c,doubled)&&doubled.pairedMagazine);
            Put(weapon,0x15C,1u);Put(weapon,0x160,166u);
        }
        definitions[5]=savedDefinition;rest[5]=savedRest;c.weaponType=2;
    }
    Put(weapon,0x15C,21u);assert(!NativeMagazine::Available(c));Put(weapon,0x15C,1u);
    for(int type:{5,6,24,25,27,32,33,34,35,36}){
        c.weaponType=type;assert(NativeMagazine::Available(c));
        assert(NativeMagazine::Create(c,target,model)&&model.weaponPart&&NativeMagazine::Destroy(model));
    }
    // Detachable SMG magazines do not require a pistol slide bone.
    const auto savedSlide=definitions[4];std::memset(definitions[4].name,0,sizeof(definitions[4].name));
    c.weaponType=33;WeaponParts::Model smg{};assert(NativeMagazine::Parts(c,smg)&&!smg.slide);
    assert(NativeMagazine::Create(c,target,model)&&NativeMagazine::Destroy(model));definitions[4]=savedSlide;c.weaponType=2;
    const float direction[]{1.f,.2f,.3f};assert(NativeMagazine::EjectCasing(c,target,direction)&&casingSpawns==1);
    spawnCasingAllocates=false;assert(!NativeMagazine::EjectCasing(c,target,direction)&&casingSpawns==1);
    spawnCasingAllocates=true;
    Put(templ,0x168,std::uintptr_t(0));assert(!NativeMagazine::EjectCasing(c,target,direction)&&casingSpawns==1);
    Put(templ,0x168,reinterpret_cast<std::uintptr_t>(shellControl));
    Put(weapon,0x100,std::uintptr_t(123));assert(NativeMagazine::EjectCasing(c,target,direction)&&casingSpawns==2); // Authored fire slot does not prove a VR casing event.
    for(int type:{10,11,12,13,14,20,32,33,34,35,36}){
        const auto before=casingSpawns;c.weaponType=type;assert(NativeMagazine::EjectCasing(c,target,direction)&&casingSpawns==before+1);
    }
    c.weaponType=17;assert(!NativeMagazine::EjectCasing(c,target,direction));c.weaponType=2;
    unsigned char viewer[8]{};Put(viewer,4,reinterpret_cast<std::uintptr_t>(occlusionGeometry));Put(occlusionGeometry,0x3C,0x139096u);
    Put(scene,0,image+0x365000);Put(reinterpret_cast<void*>(image+0x365000),0x264,image+0xFD330);Jump(0xFD330,reinterpret_cast<void*>(&RayQuery));
    const float eye[]{0,170,0},visibleCase[]{100,170,0};occlusionHit=false;
    assert(NativeMagazine::LineClear(reinterpret_cast<std::uintptr_t>(viewer),eye,visibleCase)&&occlusionQueries==1);
    occlusionHit=true;assert(!NativeMagazine::LineClear(reinterpret_cast<std::uintptr_t>(viewer),eye,visibleCase)&&occlusionQueries==2);
    unsigned restoredFlags=0;std::memcpy(&restoredFlags,occlusionGeometry+0x3C,4);assert(restoredFlags==0x139096u);
    occlusionFraction=.999f;assert(NativeMagazine::LineClear(reinterpret_cast<std::uintptr_t>(viewer),eye,visibleCase));
    // Complete native reload-effect mesh: keep all faces and UV/material data
    // instead of the open grip-hidden weapon submesh. Its dimensions must
    // match the selected ordinary/extended magazine before using it.
    unsigned char effectBase[0x70]{},effectHeader[0x3C]{};
    Put(weapon,0x15C,1u);Put(weapon,0x160,159u);Put(weapon,0x100,std::uintptr_t(0));
    Put(mesh,4,reinterpret_cast<std::uintptr_t>(effectBase));Put(effectBase,0x68,std::uint32_t(reinterpret_cast<std::uintptr_t>(effectHeader))|0x80000000u);
    Put(effectHeader,2,std::uint16_t(7));Put(effectHeader,0xC,2u);Put(effectHeader,0x14,2u);
    Put(effectBase,0x3C,0x33b482u);Put(effectBase,0x30,0.f);Put(effectBase,0x34,-.3086f);Put(effectBase,0x38,8.7088f);
    Put(effectBase,0x40,1.3888f);Put(effectBase,0x44,6.3f);Put(effectBase,0x48,4.3045f);
    assert(NativeMagazine::Describe(c,description)&&description.fullEffect&&description.feedOffset[1]==6.3f);
    assert(NativeMagazine::Create(c,target,model)&&model.fullEffect&&model.center[2]==8.7088f);
    std::uint32_t complete=0;std::memcpy(&complete,cloneBase+0x68,4);
    assert(complete==(std::uint32_t(reinterpret_cast<std::uintptr_t>(effectHeader))|0x80000000u));
    assert(NativeMagazine::Destroy(model));
    assert(NativeMagazine::Create(c,target,model,NativeMagazine::MeshSource::InstalledWeapon)&&
        model.weaponPart&&!model.fullEffect&&model.gripHalfThickness==definitions[2].size[0]);
    std::uint32_t installedMesh=0;
    std::memcpy(&installedMesh,cloneBase+0x68,4);
    assert(installedMesh!=complete&&installedMesh!=0);
    {
        const float bind[]{1,0,0,0,1,0,0,0,-1};
        std::memcpy(model.cartridgeBind,bind,sizeof(bind));model.cartridgeScale=.5f;
        assert(NativeMagazine::MoveCartridge(model,target));
        ReloadGame::Transform scaled{};
        assert(NativeMagazine::Pose(model,scaled));
        for(unsigned axis=0;axis<3;++axis)
            assert(std::fabs(scaled.basis[6+axis]-.5f*target.basis[axis])<.001f);
    }
    assert(NativeMagazine::Destroy(model));
    {
        // Case meshes are discovered before firing, across bounded slices.
        // Use the real axis metadata and verify the scaled native instance.
        constexpr unsigned count=480,index=410;
        static unsigned char records[count][0x70]{},registry[0x18]{},recordPool[0x18]{},parent[0x70]{};
        static const char name[28]="Cartridge_Rifles",group[28]="Cartridge_RifleEmpty";
        Put(reinterpret_cast<void*>(image),0x4BA0C0,reinterpret_cast<std::uintptr_t>(registry));
        Put(registry,0xC,reinterpret_cast<std::uintptr_t>(recordPool));
        Put(recordPool,4,0x70u);Put(recordPool,8,count);
        Put(recordPool,0xC,reinterpret_cast<std::uintptr_t>(records));
        Put(records[index],0x60,reinterpret_cast<std::uintptr_t>(mesh));
        Put(records[index],0x50,reinterpret_cast<std::uintptr_t>(parent));
        Put(records[index],0x68,complete);
        Put(records[index],0x6C,reinterpret_cast<std::uintptr_t>(name));
        Put(parent,0x6C,reinterpret_cast<std::uintptr_t>(group));
        const float radius[]{4.1465f,.866f,1.f};
        for(unsigned axis=0;axis<3;++axis){
            Put(effectHeader,0x20+axis*4,-radius[axis]);
            Put(effectHeader,0x2C+axis*4,radius[axis]);
        }
        const auto currentScene=reinterpret_cast<std::uintptr_t>(scene);
        NativeMagazine::PrimeCartridgeMeshes(currentScene);
        assert(NativeMagazine::cartridgeLibrary.index<=384&&!NativeMagazine::cartridgeLibrary.mesh[1]);
        assert(!NativeMagazine::CreateCartridge(6,target,model,true));
        for(unsigned tick=0;tick<16&&!NativeMagazine::cartridgeLibrary.mesh[1];++tick)
            NativeMagazine::PrimeCartridgeMeshes(currentScene);
        assert(NativeMagazine::cartridgeLibrary.mesh[1]==reinterpret_cast<std::uintptr_t>(mesh));
        NativeMagazine::UseWeaponParts(false);
        assert(NativeMagazine::CreateCartridge(6,target,model,true));
        assert(std::fabs(model.cartridgeScale*2*radius[0]-4.f)<.001f&&active);
        for(unsigned axis=0;axis<3;++axis)
            assert(std::fabs(pose.basis[6+axis]-model.cartridgeScale*target.basis[axis])<.001f);
        assert(NativeMagazine::Destroy(model));
        assert(NativeMagazine::CreateCartridge(31,target,model,false)&&model.cartridgeScale==1.f);
        for(unsigned axis=0;axis<3;++axis)assert(pose.basis[6+axis]==target.basis[axis]);
        assert(NativeMagazine::Destroy(model));
        assert(NativeMagazine::CreateCartridge(22,target,model,false));
        assert(std::fabs(model.halfExtents[0]*model.dartScale[0]-1.3f)<.001f);
        assert(std::fabs(model.halfExtents[1]*model.dartScale[1]-.25f)<.001f);
        for(unsigned axis=0;axis<3;++axis)
            assert(std::fabs(pose.basis[6+axis]-model.dartScale[0]*target.basis[axis])<.001f);
        assert(NativeMagazine::Destroy(model));
        NativeMagazine::UseWeaponParts(true);
        Put(reinterpret_cast<void*>(image),0x4BA0C0,std::uintptr_t(0));
    }
    WeaponParts::Model installedParts{};
    NativeMagazine::Model installedShape{};
    bool installedAvailable=false;
    assert(NativeMagazine::InspectInstalled(c,installedParts,installedShape,installedAvailable)&&installedAvailable);
    assert(installedParts.clip==2&&!installedShape.fullEffect&&installedShape.gripHalfThickness==definitions[2].size[0]);
    auto unresolved=c;
    unresolved.weaponRef=0;
    assert(NativeMagazine::InspectInstalled(unresolved,installedParts,installedShape,installedAvailable)&&!installedAvailable);
    Put(weapon,0x160,166u);
    assert(NativeMagazine::InspectInstalled(c,installedParts,installedShape,installedAvailable)&&installedAvailable);
    assert(installedParts.clip==5&&installedShape.halfExtents[1]==11.5f);
    assert(NativeMagazine::Describe(c,description)&&!description.fullEffect); // Never use a short asset for an extended clip.
    Put(effectBase,0x44,11.5f);assert(NativeMagazine::Describe(c,description)&&description.fullEffect);
    assert(NativeMagazine::Create(c,target,model)&&model.fullEffect&&model.halfExtents[1]==11.5f);
    // A scene ammo object is borrowed in place: no duplicate, no Delete and
    // no inventory mutation until the hands adapter receives a chest release.
    Put(clone,0x4C,1u);Put(clone,0x58,0u);Put(clone,0x84,12);Put(body,0x24,model.object);const auto beforeAdopt=duplicates;
    Put(cloneBase,0x3C,0x40081u);
    NativeMagazine::Model borrowed{};assert(NativeMagazine::InspectPickup(3,model.object,borrowed)&&borrowed.borrowed&&borrowed.ammoType==65);
    borrowed={};assert(NativeMagazine::Adopt(c,3,model.object,borrowed)&&borrowed.object==model.object&&duplicates==beforeAdopt);
    assert(NativeMagazine::Move(borrowed,target)&&NativeMagazine::Pose(borrowed,read));
    assert(std::fabs(read.position[1]-target.position[1])<.001f);
    auto protectedModel=borrowed;assert(!NativeMagazine::Destroy(protectedModel)&&NativeMagazine::Current(borrowed)&&!deleted);
    assert(NativeMagazine::Drop(borrowed,velocity));std::uint32_t borrowedFlags=0;
    assert(NativeMagazine::Read(reinterpret_cast<std::uintptr_t>(cloneBase)+0x3C,borrowedFlags)&&borrowedFlags==0x40081u);
    // A transform scheduled a native update after the original flags were
    // saved. Collection must retain its queue bit until the engine drains it.
    Put(cloneBase,0x3C,0x20040080u);
    assert(NativeMagazine::PrepareCollection(borrowed)&&NativeMagazine::Read(reinterpret_cast<std::uintptr_t>(cloneBase)+0x3C,borrowedFlags)&&borrowedFlags==0x20040081u);
    auto capturedQueued=borrowed;capturedQueued.originalControls|=0x20000000u;Put(cloneBase,0x3C,0x40080u);
    assert(NativeMagazine::PrepareCollection(capturedQueued)&&NativeMagazine::Read(reinterpret_cast<std::uintptr_t>(cloneBase)+0x3C,borrowedFlags)&&borrowedFlags==0x40081u);
    Put(clone,0x58,7u);
    NativeMagazine::Model forbidden{};assert(!NativeMagazine::InspectPickup(3,model.object,forbidden));
    Put(clone,0x58,0u);const char activateName[]="Activate";
    Put(reinterpret_cast<void*>(image+0x5A34C4),0,reinterpret_cast<std::uintptr_t>(activateName));Put(reinterpret_cast<void*>(image+0x5A34C8),0,55u);
    ReloadGame::Context noGun{};NativeMagazine::Model withoutGun{};
    assert(NativeMagazine::Adopt(noGun,3,model.object,withoutGun)&&withoutGun.borrowed&&withoutGun.activate==55);
    unsigned char display[8]{},displayGeom[0x70]{},displayPrimitive[0x40]{};
    const float childPose[12]{1,0,0,0,1,0,0,0,-1,7,-4,12};
    const float childBounds[6]{1,1,1,3,5,7};
    std::memcpy(displayGeom,childPose,sizeof(childPose));
    std::memcpy(displayPrimitive+0x20,childBounds,sizeof(childBounds));
    Put(display,4,reinterpret_cast<std::uintptr_t>(displayGeom));
    Put(displayGeom,0x50,reinterpret_cast<std::uintptr_t>(cloneBase));
    Put(displayGeom,0x60,reinterpret_cast<std::uintptr_t>(display));
    Put(displayGeom,0x68,std::uint32_t(reinterpret_cast<std::uintptr_t>(displayPrimitive))|0x80000000u);
    Put(clone,0x3C,reinterpret_cast<std::uintptr_t>(displayGeom));
    Put(clone,0x40,reinterpret_cast<std::uintptr_t>(displayGeom));
    NativeMagazine::Model missionShape{};
    assert(NativeMagazine::InspectPickup(3,model.object,missionShape,true));
    assert(missionShape.center[0]==11&&missionShape.center[1]==-1&&missionShape.center[2]==10);
    assert(missionShape.halfExtents[0]==3&&missionShape.halfExtents[1]==2&&missionShape.halfExtents[2]==1);
    carriedDisplayFixture=displayGeom;
    Put(displayGeom,0x3C,0x20004000u); // Room membership was enabled before pickup.
    NativeMagazine::Model missionHold{};
    assert(NativeMagazine::Adopt(c,3,model.object,missionHold,true)&&missionHold.carriedMeshControls==0x40000u);
    assert(NativeMagazine::PrepareCollection(missionHold));
    std::uint32_t displayFlags=0;
    assert(NativeMagazine::Read(reinterpret_cast<std::uintptr_t>(displayGeom)+0x3C,displayFlags)&&displayFlags==0x20004000u);
    carriedDisplayFixture=nullptr;
    Put(clone,0x3C,0u);Put(clone,0x40,0u);
    Put(cloneBase,0x40,50.f);Put(cloneBase,0x44,50.f);Put(cloneBase,0x48,50.f);
    NativeMagazine::Model handle{};assert(NativeMagazine::InspectPickup(3,model.object,handle)&&handle.halfExtents[1]<10);
    Put(cloneBase,0x40,1.3888f);Put(cloneBase,0x44,11.5f);Put(cloneBase,0x48,4.3045f);
    Put(clone,0x58,0u);assert(NativeMagazine::Destroy(model));
    // Stock semi-auto pistols use the same verified template selector, but
    // their own clip/slide indices and model dimensions. Revolvers stay out.
    Put(modifier,0x10,std::uint16_t(5));Put(animation,0x1FC,5u);
    std::strcpy(definitions[3].name,"w_bone_slide");std::strcpy(definitions[4].name,"w_bone_hammer");
    Put(weapon,0x160,159u);Put(effectBase,0x44,6.3f);
    for(int type:{2,3,10,11,12,13,20}){c.weaponType=type;WeaponParts::Model own{};
        std::strcpy(definitions[3].name,type==11?"w_bone_silde":"w_bone_slide");
        assert(NativeMagazine::Available(c)&&WeaponParts::InspectWeapon(image,c.weapon,c.weaponGeometry,[](auto at,auto& out){return NativeMagazine::Read(at,out);},own));
        assert(own.count==5&&own.slide==3&&own.clip==2);
        assert(NativeMagazine::Create(c,target,model)&&model.weaponType==type);assert(NativeMagazine::Destroy(model));}
    Put(cloneModifier,0x10,std::uint16_t(5)); // The fixture clone must match the new five-bone source rig.
    for(int type:{5,6}){
        c.weaponType=type;
        assert(NativeMagazine::Create(c,target,model)&&model.weaponPart&&model.fullEffect);
        assert(NativeMagazine::Destroy(model));
        Put(effectBase,0x40,3.2f);
        assert(NativeMagazine::Create(c,target,model)&&model.weaponPart&&!model.fullEffect);
        assert(NativeMagazine::Destroy(model));
        Put(effectBase,0x40,1.3888f);
    }
    for(int type:{14,17,18,19,186,15,16}){c.weaponType=type;assert(!NativeMagazine::Available(c));}
    // SP12 has no legacy clip. A visible clip_large upgrade enables a box;
    // an unrelated visible shell holder must never become the magazine.
    Put(weapon,0x10C,0u);Put(weapon,0x15C,1u);definitions[2].id=166;definitions[4].id=193;
    std::strcpy(definitions[2].name,"w_bone_clip_large");std::strcpy(definitions[4].name,"w_bone_shellmount");
    Put(weapon,0x160,193u);WeaponParts::Model shotgun{};c.weaponType=7;
    assert(!NativeMagazine::Available(c));
    assert(!WeaponParts::InspectWeapon(image,c.weapon,c.weaponGeometry,[](auto at,auto& out){return NativeMagazine::Read(at,out);},shotgun));
    Put(weapon,0x160,166u);assert(WeaponParts::InspectWeapon(image,c.weapon,c.weaponGeometry,[](auto at,auto& out){return NativeMagazine::Read(at,out);},shotgun)&&shotgun.clip==2);assert(NativeMagazine::Available(c));
    // Actual W2000 uses clip_01/02 and slide_01/02, with legacy clip index0.
    Put(weapon,0x10C,0u);Put(weapon,0x15C,2u);Put(weapon,0x160,unsigned(definitions[2].id));
    definitions[3].id=201;definitions[4].id=202;Put(weapon,0x164,202u);
    std::strcpy(definitions[2].name,"w_bone_clip_01");std::strcpy(definitions[3].name,"w_bone_slide_01");std::strcpy(definitions[4].name,"w_bone_slide_02");
    WeaponParts::Model upgraded{};assert(WeaponParts::InspectWeapon(image,c.weapon,c.weaponGeometry,[](auto at,auto& out){return NativeMagazine::Read(at,out);},upgraded));
    assert(upgraded.clip==2&&upgraded.slide==4&&upgraded.longSlide==0);Put(weapon,0x10C,2u);
    // Revolver/shotgun mechanisms are inspectable without a detachable clip.
    std::strcpy(definitions[2].name,"w_bone_bullet_01");std::strcpy(definitions[3].name,"w_bone_cylinder");
    WeaponParts::Model mechanism{};
    assert(WeaponParts::InspectMechanism(image,c.weaponGeometry,[](auto at,auto& out){return NativeMagazine::Read(at,out);},mechanism));
    assert(mechanism.cylinder==3&&mechanism.frame==1&&mechanism.clip==0);
    assert(!WeaponParts::InspectWeapon(image,c.weapon,c.weaponGeometry,[](auto at,auto& out){return NativeMagazine::Read(at,out);},mechanism));
    {
        // Real Snubby ordering: the first chamber is LAST in the bone table.
        // All six native meshes remain independent children of the group.
        std::memset(definitions,0,sizeof(definitions));
        mechanism.count=12;mechanism.cylinder=4;mechanism.definitions=reinterpret_cast<std::uintptr_t>(definitions);
        definitions[5].parent=4;
        for(unsigned i=6;i<12;++i){definitions[i].parent=5;std::snprintf(definitions[i].name,34,"w_bone_bullet_%02u",i==11?1:i-4);}
        auto read=[](auto at,auto& value){return NativeMagazine::Read(at,value);};unsigned hidden=0;
        for(unsigned loaded=0;loaded<=6;++loaded){assert(CylinderRounds::Mask(mechanism,6,loaded,read,hidden));
            assert(!(hidden&((1u<<4)|(1u<<5))));
            assert(bool(hidden&(1u<<11))==(loaded==0));
            unsigned count=0;for(unsigned i=6;i<12;++i)if(hidden&(1u<<i))++count;assert(count==6-loaded);
        }
        assert(!CylinderRounds::Mask(mechanism,6,7,read,hidden));
        definitions[6].parent=1;assert(!CylinderRounds::Mask(mechanism,6,2,read,hidden));definitions[6].parent=5;
        std::strcpy(definitions[6].name,"w_bone_bullet_01");assert(!CylinderRounds::Mask(mechanism,6,2,read,hidden));
        std::strcpy(definitions[6].name,"w_bone_bullet_02");
        CylinderRounds::Cache cache;CylinderRounds::Identity identity{1,2,3,4};bool valid=true;unsigned current=0,calls=0;
        auto live=[&](auto id,unsigned count){return valid&&id==identity&&count==12;};
        auto hide=[&](auto ground,unsigned i,bool value){assert(ground==3&&i>=6&&i<12);++calls;if(value)current|=1u<<i;else current&=~(1u<<i);};
        assert(CylinderRounds::Mask(mechanism,6,0,read,hidden));cache.Apply(identity,12,hidden,live,hide);assert(current==hidden&&calls==6);
        for(unsigned loaded=1;loaded<=6;++loaded){assert(CylinderRounds::Mask(mechanism,6,loaded,read,hidden));cache.Apply(identity,12,hidden,live,hide);assert(current==hidden&&calls==6+loaded);}
        cache.Apply(identity,12,hidden,live,hide);assert(calls==12); // Unchanged frames do not toggle native bones.
        assert(CylinderRounds::Mask(mechanism,6,0,read,hidden));cache.Apply(identity,12,hidden,live,hide);
        cache.Reset(live,hide);assert(!current&&!cache.hidden); // Dropping/switching restores only our numbered meshes.
        cache.Apply(identity,12,hidden,live,hide);valid=false;const auto before=calls;
        cache.Reset(live,hide);assert(calls==before&&!cache.hidden); // Recycled scene/REF never receives writes.
    }
    VirtualFree(reinterpret_cast<void*>(image),0,MEM_RELEASE);
    std::puts("Native magazine adapter PASS: original x86 DuplicateInit lifecycle, phase-5-before-activation, failed initialization cleanup, transforms, rigid body and scene checks.");
}
