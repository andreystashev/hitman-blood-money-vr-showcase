#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "MinHook.h"
#include "hands_aim.hpp"
#include "weapon_grip_variant.hpp"
#include "hands_native_laser.hpp"
#include "../../reload/src/weapon_parts.hpp"

namespace {
void Require(bool value, const char* text) {
    if (!value) { std::fprintf(stderr,"FAIL: %s\n",text); std::exit(1); }
}
template<class T> void Put(void* base, unsigned offset, const T& value) {
    std::memcpy(static_cast<unsigned char*>(base)+offset,&value,sizeof(value));
}
void Pointer(void* base, unsigned offset, const void* value) {
    Put(base,offset,reinterpret_cast<uintptr_t>(value));
}
template<class T> T Get(const void* base, unsigned offset) {
    T value{}; std::memcpy(&value,static_cast<const unsigned char*>(base)+offset,sizeof(value)); return value;
}
using Vec = std::array<float,3>;
struct Fixture {
    unsigned char* executable = nullptr;
    unsigned char* nativeDebugPage = nullptr;
    void* nativeDebugHandler=nullptr;
    std::array<unsigned char,0xA44> data{};
    std::array<unsigned char,0x1054> player{};
    std::array<unsigned char,0xB54> npc{};
    std::array<unsigned char,0x320> modifier{}, gui{};
    std::array<unsigned char,0xBC> sys{};
    std::array<unsigned char,0xBD> engine{};
    std::array<unsigned char,8> menu{}, collisionRoot{};
    std::array<unsigned char,0x40> actorGeometry{};
    std::array<uintptr_t,154> collisionTable{};
    unsigned laserQueries=0,flagsCalls=0;bool laserHit=true;
    unsigned laserRef=123;
    Vec laserPoint{30,45,60};

    std::array<unsigned char,0x4C> segment{}, npcSegment{};
    std::array<unsigned char,0x1C0> weapons[3]{};
    std::array<uintptr_t,308> actorTable{};
    std::array<uintptr_t,200> weaponTable{};
    std::array<uintptr_t,200> laserTable{};
    Vec muzzle[3] = {{10,20,30},{-10,25,30},{200,300,400}};
    Vec camera = {1000,2000,3000};
    Vec shotOrigin{}, shotTarget{}, shotDirection{}, rayStart{}, rayEnd{};
    unsigned nativeShots = 0, nativeRays = 0;
    unsigned observedCartridge=0;
    unsigned nativeStarts = 0;
    unsigned nativeStateCalls=0;
    unsigned startPerWeapon[3]{},burstAmmo=20;
    unsigned nativeEnds=0,endPerWeapon[3]{};
    unsigned playerWeapon[2]{0,1};
    unsigned ammo = 7;
    float speed = 45000, precision = .4f, range = 12000;
    float observedSpeed = 0, observedPrecision = 0, observedRange = 0;
    bool scoped = true, hit = true, projectileAlign = true;
    bool laserUpgrade=false,shortMiss=false;
    bool nestedScopeUnchanged = false;
    int selected = 0;
    int itemType=2; // Actual EXE Custom_Pistol, including native dual children.
    float alignBasis[9] = {1,0,0, 0,0,1, 0,1,0};
    float attachmentBasis[9] = {0,1,0, 0,0,1, 1,0,0};
    std::array<unsigned char,8> mainGeometry{};
    float mainData[12]={1,0,0,0,0,1,0,1,0,0,0,0};
    Vec localMuzzle={20,0,0};
    unsigned mainTransformCalls=0;
    std::array<std::array<unsigned char,0x40>,3> weaponGeometry{};
}* fixture;
LONG CALLBACK EmulateSyntheticDebugRead(EXCEPTION_POINTERS* exception) {
    const auto* record=exception->ExceptionRecord;auto* context=exception->ContextRecord;
    if(record->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION||record->NumberParameters<2||
       record->ExceptionInformation[0]!=0||record->ExceptionInformation[1]!=0x99BF2C)return EXCEPTION_CONTINUE_SEARCH;
    unsigned char opcode[5]{};SIZE_T count=0;
    constexpr unsigned char expected[]{0xA1,0x2C,0xBF,0x99,0};
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(context->Eip),opcode,sizeof(opcode),&count)||
       count!=sizeof(opcode)||std::memcmp(opcode,expected,sizeof(expected))!=0)return EXCEPTION_CONTINUE_SEARCH;
    // The independently verified native debug DWORD is absent only from this
    // synthetic image. Emulate that single exact read; every other exception
    // remains a real fixture/backend failure.
    context->Eax=0;context->Eip+=sizeof(expected);return EXCEPTION_CONTINUE_EXECUTION;
}
unsigned WeaponIndex(const void* item) {
    for (unsigned i = 0; i < 3; ++i) if (item == fixture->weapons[i].data()) return i;
    Require(false,"known item at native fixture"); return 0;
}
void* __fastcall Right(void* owner, void*) {
    return owner == fixture->player.data() ? fixture->weapons[fixture->playerWeapon[1]].data() : fixture->weapons[2].data();
}
void* __fastcall Left(void* owner, void*) {
    return owner == fixture->player.data() ? fixture->weapons[fixture->playerWeapon[0]].data() : nullptr;
}
void* __fastcall MuzzleGeom(void*, void*) {
    return fixture->projectileAlign ? fixture->menu.data() : nullptr;
}
void* __fastcall AmmoTemplate(void*, void*) { return fixture->menu.data(); }
bool __fastcall HasLaser(void*,void*){return fixture->laserUpgrade;}
void __fastcall NativeFireStart(void* item, void*) {
    ++fixture->nativeStarts;++fixture->startPerWeapon[WeaponIndex(item)];
    Require(fixture->burstAmmo>0,"native startup fixture has burst ammunition");--fixture->burstAmmo;
    Put(item,0x9C,Get<unsigned>(item,0xA8)==4?Get<unsigned>(item,0x94):unsigned{1});
}
void __fastcall NativeFireEnd(void* item,void*) {
    ++fixture->nativeEnds;++fixture->endPerWeapon[WeaponIndex(item)];
    Put(item,0x9C,unsigned{0});
}
bool __fastcall NativeWeaponState(void* item,void*,unsigned state,void* command) {
    ++fixture->nativeStateCalls;
    Require(command==nullptr,"controller state transition has no native script command");
    if(Get<unsigned>(item,0x4C)==state)return true;
    using FireFn=void(__thiscall*)(void*);
    if(state==8&&!Get<unsigned char>(item,0xA3)) {
        Put(item,0xA3,static_cast<unsigned char>(1));
        reinterpret_cast<FireFn>(fixture->executable+0x1125B0)(item);
    }else if(state==1&&Get<unsigned char>(item,0xA3)) {
        Put(item,0xA3,static_cast<unsigned char>(0));
        reinterpret_cast<FireFn>(fixture->executable+0x10FBE0)(item);
    }
    Put(item,0x4C,state);return true;
}
void __fastcall RootMuzzle(void* item, void*, float* out) {
    std::memcpy(out,fixture->muzzle[WeaponIndex(item)].data(),3*sizeof(float));
}
void __fastcall MainTransform(void*, void*, float* basis, float* pos, unsigned bone) {
    ++fixture->mainTransformCalls;
    Require(bone == 31 || bone == 32,"native primitive attachment bone passed");
    std::memcpy(basis,fixture->attachmentBasis,9*sizeof(float));
    std::memset(pos,0,3*sizeof(float));
}
void __fastcall FireTransform(void*, void*, float* basis, float* pos) {
    std::memcpy(basis,fixture->alignBasis,9*sizeof(float));std::memcpy(pos,fixture->localMuzzle.data(),3*sizeof(float));
}
void* __fastcall MainGeometry(void*,void*) {return fixture->mainGeometry.data();}
void __fastcall GeometryTransform(void* geometry,void*,float* basis,float* pos) {
    Require(geometry==fixture->mainData,"native geometry wrapper passes BaseGeom into MatPos");
    std::memcpy(basis,fixture->mainData,9*sizeof(float));std::memcpy(pos,fixture->mainData+9,3*sizeof(float));
}
bool __fastcall NativeScope(void*, void*) { return fixture->scoped; }
void __fastcall NativeFire(void* item, void*) {
    fixture->observedCartridge=Get<unsigned>(item,0xBC);
    ++fixture->nativeShots;
    Require(fixture->ammo > 0,"native ammo remains responsible for consumption"); --fixture->ammo;
    const auto scope = reinterpret_cast<bool (__thiscall*)(void*)>(fixture->executable+0x114580);
    const auto outsideScope = reinterpret_cast<bool (__thiscall*)(void*)>(fixture->executable+0x1F1810);
    fixture->nestedScopeUnchanged = outsideScope(fixture->player.data());
    fixture->shotOrigin = scope(fixture->player.data()) ? fixture->camera : fixture->muzzle[WeaponIndex(item)];
    // Model the actual CProjectileActivate constructor argument copied by
    // native FireRound. Its precision, speed, range and ammo remain untouched.
    fixture->shotTarget = Get<Vec>(item,0x84);
    fixture->observedSpeed = fixture->speed; fixture->observedPrecision = fixture->precision;
    fixture->observedRange = fixture->range;
    float length = 0;
    for (unsigned axis = 0; axis < 3; ++axis) {
        fixture->shotDirection[axis] = fixture->shotTarget[axis]-fixture->shotOrigin[axis];
        length += fixture->shotDirection[axis]*fixture->shotDirection[axis];
    }
    for (float& axis : fixture->shotDirection) axis /= std::sqrt(length);
}
void __fastcall NativeSegment(void* segment, void*) {
    ++fixture->nativeRays;
    fixture->rayStart = Get<Vec>(segment,0x10); fixture->rayEnd = Get<Vec>(segment,0x1C);
    if(segment==fixture->segment.data())Require(Get<unsigned char>(segment,8)==1&&Get<unsigned char>(segment,9)==1&&Get<unsigned char>(segment,10)==0,
        "each independent ray queries static and dynamic geometry instead of alternating surfaces");
    const DWORD misses=Get<DWORD>(segment,0xC);
    const float skipped=misses*std::min(Get<float>(segment,4),4000.f)*.25f;
    if(segment==fixture->segment.data())Require(skipped==0&&Get<DWORD>(segment,0x48)==0,
        "fresh controller ray clears hit history without skipping nearby walls by native miss offset");
    Put(segment,0x48,fixture->hit?reinterpret_cast<uintptr_t>(fixture->npc.data()):uintptr_t{0});
    Put(segment,0xC,fixture->hit?DWORD{0}:misses+1);
    Vec result = fixture->rayEnd;
    if(fixture->shortMiss)for(unsigned a=0;a<3;++a)result[a]=fixture->rayStart[a]+.5f*(fixture->rayEnd[a]-fixture->rayStart[a]);
    if (fixture->hit)
        for (unsigned axis = 0; axis < 3; ++axis)
            result[axis] = fixture->rayStart[axis]+.0125f*(fixture->rayEnd[axis]-fixture->rayStart[axis]);
    Put(segment,0x2C,result);
}
void __fastcall NativeFlags(void* geometry,void*,unsigned set,unsigned clear){
    Require(geometry==fixture->actorGeometry.data()||geometry==fixture->weaponGeometry[0].data()||geometry==fixture->weaponGeometry[1].data(),"laser excludes only current player and independently held weapons");
    Put(geometry,0x3C,(Get<unsigned>(geometry,0x3C)|set)&~clear);++fixture->flagsCalls;
}
bool __fastcall NativeLaserCollision(void* root,void*,void* collision,int tree,int mask,int material,bool statics,bool dynamics){
    Require(root==fixture->collisionRoot.data()&&tree==0&&mask==2&&material==-1&&statics&&dynamics,
        "left-only laser uses native aim query filters");
    Require(!(Get<unsigned>(fixture->actorGeometry.data(),0x3C)&2u),"player body is excluded inside native laser query");
    Require(!(Get<unsigned>(fixture->weaponGeometry[0].data(),0x3C)&2u)&&!(Get<unsigned>(fixture->weaponGeometry[1].data(),0x3C)&2u),"left laser cannot hit either held weapon before the actual surface");
    const auto origin=Get<Vec>(collision,0),delta=Get<Vec>(collision,0xC);
    Require(origin==fixture->muzzle[0]&&delta[1]>9000,"left-only collision follows controller muzzle ray");
    Put(collision,0x18,fixture->laserPoint);Put(collision,0x24,.01f);Put(collision,0x3C,fixture->laserRef);
    ++fixture->laserQueries;return fixture->laserHit;
}
void Dword(unsigned char* code, size_t& cursor, uintptr_t value) {
    std::memcpy(code+cursor,&value,4); cursor += 4;
}
void MakeCode(Fixture& f) {
    auto* type=f.executable+0x2186E0;
    constexpr unsigned char typePrefix[]{0x56,0x8B,0x74,0x24,0x08,0x85,0xF6,0x0F,0x84,0xB8,0,0,0,0x8B,0x06};
    std::memcpy(type,typePrefix,sizeof(typePrefix));
    // Keep the checked cdecl prefix, then return the fixture's explicit type.
    type[15]=0xA1;const auto typeAddress=reinterpret_cast<std::uintptr_t>(&f.itemType);
    std::memcpy(type+16,&typeAddress,4);type[20]=0x5E;type[21]=0xC3;
    unsigned char* code = f.executable+0x10FB10;
    constexpr unsigned char target[] = {
        0x8B,0x44,0x24,0x04,0xD9,0x40,0x04,0xD9,0x40,0x08,0x8B,0x00,
        0xD9,0xC9,0x89,0x81,0x84,0x00,0x00,0x00,0xD9,0x99,0x88,0x00,0x00,0x00,
        0xD9,0x99,0x8C,0x00,0x00,0x00,0xC2,0x04,0x00
    };
    std::memcpy(code,target,sizeof(target));
    code = f.executable+0x1142F0;
    constexpr unsigned char fire[] = {
        0xA1,0x2C,0xBF,0x99,0x00,0x81,0xEC,0xC8,0x00,0x00,0x00,0x85,0xC0,0x53,0x55,0x56,0xB8
    };
    std::memcpy(code,fire,sizeof(fire)); size_t cursor = sizeof(fire);
    // A1's actual native absolute operand remains byte-for-byte identical.
    // The fixture commits its backing debug-global page at that address.
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeFire));
    constexpr unsigned char fireEnd[] = {0xFF,0xD0,0x5E,0x5D,0x5B,0x81,0xC4,0xC8,0,0,0,0xC3};
    std::memcpy(code+cursor,fireEnd,sizeof(fireEnd));
    code = f.executable+0x1125B0;
    constexpr unsigned char start[] = {
        0x56,0x8B,0xF1,0x8B,0x06,0xC6,0x86,0xA0,0,0,0,0,
        0xFF,0x90,0xBC,0x02,0,0,0x85,0xC0,0x8B,0xCE,0xB8
    };
    std::memcpy(code,start,sizeof(start)); cursor = sizeof(start);
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeFireStart));
    constexpr unsigned char startEnd[] = {0xFF,0xD0,0x5E,0xC3};
    std::memcpy(code+cursor,startEnd,sizeof(startEnd));
    code=f.executable+0x114C70;
    constexpr unsigned char state[]{0x56,0x8B,0xF1,0x8B,0x46,0x4C,0x57,0x8B,0x7C,0x24,0x0C,0x3B,0xF8,
        0x5F,0x5E,0xB8};
    std::memcpy(code,state,sizeof(state));cursor=sizeof(state);
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeWeaponState));code[cursor++]=0xFF;code[cursor++]=0xE0;
    code=f.executable+0x10FBE0;
    constexpr unsigned char end[]{0x83,0xEC,0x08,0x56,0x8B,0xF1,0x8B,0x46,0x08,0x85,0xC0,
        0x0F,0x84,0xFE,0,0,0,0x8B,0xCE,0xB8};
    std::memcpy(code,end,sizeof(end));cursor=sizeof(end);
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeFireEnd));
    constexpr unsigned char endTail[]{0xFF,0xD0,0x5E,0x83,0xC4,0x08,0xC3};
    std::memcpy(code+cursor,endTail,sizeof(endTail));
    // Preserve the actual conditional displacement, including its zero-owner
    // exit; normal fixture weapons have a nonzero owner and reach NativeEnd.
    constexpr unsigned char noOwnerEnd[]{0x5E,0x83,0xC4,0x08,0xC3};
    std::memcpy(code+17+0xFE,noOwnerEnd,sizeof(noOwnerEnd));
    // Preserve the exact native caller return address 514589 for the one
    // scoped-muzzle-origin query. Other nested scope queries remain original.
    code = f.executable+0x114580;
    std::memset(code,0x90,4); code[4] = 0xE8;
    const int32_t scopeCall = static_cast<int32_t>(0x1F1810-0x114589);
    std::memcpy(code+5,&scopeCall,4); code[9] = 0xC3;
    code = f.executable+0x25AFE0;
    constexpr unsigned char segment[] = {
        0x81,0xEC,0x80,0,0,0,0x56,0x8B,0xF1,0xD9,0x46,0x04,0xDD,0xD8,0xB8
    };
    std::memcpy(code,segment,sizeof(segment)); cursor = sizeof(segment);
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeSegment));
    constexpr unsigned char segmentEnd[] = {0xFF,0xD0,0x5E,0x81,0xC4,0x80,0,0,0,0xC3};
    std::memcpy(code+cursor,segmentEnd,sizeof(segmentEnd));
    code = f.executable+0x1F1810;
    constexpr unsigned char scope[] = {0x8B,0x81,0x50,0x0B,0,0,0x85,0xC0,0x75,0x03,0x32,0xC0,0xC3,0xB8};
    std::memcpy(code,scope,sizeof(scope)); cursor = sizeof(scope);
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeScope)); code[cursor++] = 0xFF; code[cursor++] = 0xE0;
    constexpr unsigned char left[] = {0x8B,0x81,0xC8,0x02,0,0,0x81,0xC1,0xC8,0x02,0,0};
    constexpr unsigned char right[] = {0x8B,0x81,0x48,0x03,0,0,0x81,0xC1,0x48,0x03,0,0};
    std::memcpy(f.executable+0x11DC30,left,sizeof(left));
    std::memcpy(f.executable+0x11DBF0,right,sizeof(right));
    constexpr unsigned char attach[]={0x83,0xEC,0x38,0x53,0x8B,0xD9,0x83,0x7B,0x14,0x0C};
    std::memcpy(f.executable+0x6F6A0,attach,sizeof(attach));
    constexpr unsigned char geometry[]={0x8B,0x49,0x04,0xE9,0xE8,0xB5,0xF4,0xFF};
    std::memcpy(f.executable+0xE5E40,geometry,sizeof(geometry));
    code=f.executable+0x31430;code[0]=0xB8;cursor=1;
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&GeometryTransform));code[cursor++]=0xFF;code[cursor++]=0xE0;
    code=f.executable+0x33FC0;code[0]=0xB8;cursor=1;
    Dword(code,cursor,reinterpret_cast<uintptr_t>(&NativeFlags));code[cursor++]=0xFF;code[cursor++]=0xE0;
    FlushInstructionCache(GetCurrentProcess(),f.executable,0x5C0000);
}
void Prepare(Fixture& f) {
    // Link the test host at 0x10000000 with ASLR disabled to leave this native
    // address free. Reserve before the arbitrary synthetic image, so it cannot
    // occupy FireRound's verified absolute DWORD operand at 0x99BF2C.
    f.nativeDebugPage = static_cast<unsigned char*>(VirtualAlloc(reinterpret_cast<void*>(0x990000),
        0x10000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(f.nativeDebugPage){
        Require(f.nativeDebugPage==reinterpret_cast<unsigned char*>(0x990000),"backing fixture owns the exact native operand address");
        Put(f.nativeDebugPage,0xBF2C,DWORD{0});
    }else{
        // Windows can already map a read-only NLS page at this address before
        // main. The synthetic native prefix merely reads/tests its value and
        // has no branch on it. Verify it is readable; never write to, protect,
        // unmap or free a page owned by the system or the test executable.
        DWORD backing{};SIZE_T read=0;
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(0x99BF2C),&backing,sizeof(backing),&read)||read!=sizeof(backing)){
            f.nativeDebugHandler=AddVectoredExceptionHandler(1,EmulateSyntheticDebugRead);
            Require(f.nativeDebugHandler,"synthetic image emulates only its unavailable exact native debug-global read");
        }
    }
    f.executable = static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5C0000,
        MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
    Require(f.executable,"synthetic supported executable");
    IMAGE_DOS_HEADER dos{}; dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
    IMAGE_NT_HEADERS32 nt{}; nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386; nt.FileHeader.TimeDateStamp = 0x4492B845;
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    nt.OptionalHeader.ImageBase = 0x400000;
    nt.OptionalHeader.SizeOfImage = 0x5C0000;
    Put(f.executable,0,dos); Put(f.executable,0x100,nt);
    Pointer(f.executable,0x42083C,f.data.data()); Pointer(f.executable,0x420820,f.sys.data());
    Pointer(f.data.data(),0xA40,f.player.data()); Pointer(f.data.data(),0xA1C,f.menu.data());
    Pointer(f.menu.data(),4,f.gui.data()); Pointer(f.sys.data(),0xB8,f.engine.data());
    Pointer(f.player.data(),0x84,f.modifier.data()); Pointer(f.player.data(),0x814,f.segment.data());
    Pointer(f.player.data(),0xB50,f.menu.data()); Pointer(f.player.data(),0,f.actorTable.data());
    Pointer(f.npc.data(),0,f.actorTable.data());
    f.actorTable[306] = reinterpret_cast<uintptr_t>(&Left); f.actorTable[307] = reinterpret_cast<uintptr_t>(&Right);
    f.weaponTable[183] = reinterpret_cast<uintptr_t>(&MuzzleGeom);
    f.weaponTable[175] = reinterpret_cast<uintptr_t>(&AmmoTemplate);
    f.weaponTable[184] = reinterpret_cast<uintptr_t>(&RootMuzzle);
    f.weaponTable[155] = reinterpret_cast<uintptr_t>(&MainTransform);
    f.weaponTable[154] = reinterpret_cast<uintptr_t>(&MainGeometry);
    Pointer(f.mainGeometry.data(),4,f.mainData);
    for(unsigned i=0;i<3;++i)Pointer(f.weapons[i].data(),4,f.weaponGeometry[i].data());
    f.weaponTable[182] = reinterpret_cast<uintptr_t>(&FireTransform);
    f.weaponTable[199]=reinterpret_cast<uintptr_t>(f.executable+0x1125B0);
    f.weaponTable[151]=reinterpret_cast<uintptr_t>(f.executable+0x114C70);
    for (auto& weapon : f.weapons){Pointer(weapon.data(),0,f.weaponTable.data());Put(weapon.data(),8,DWORD{1});}
    Put(f.player.data(),0x330,unsigned{32}); Put(f.player.data(),0x3B0,unsigned{31});
    Put(f.player.data(),0x328,unsigned{101});Put(f.player.data(),0x3A8,unsigned{102});
    Put(f.modifier.data(),0x14,unsigned{2});
    for(unsigned hand=0;hand<2;++hand) {
        const unsigned offset=0x18+hand*0x38;
        Put(f.modifier.data(),offset,unsigned{101+hand});Put(f.modifier.data(),offset+4,unsigned{hand?31u:32u});
        std::memcpy(f.modifier.data()+offset+8,f.attachmentBasis,sizeof(f.attachmentBasis));
    }
    const Vec nativeTarget = {10,500,30};
    for (auto& weapon : f.weapons) Put(weapon.data(),0x84,nativeTarget);
    Put(f.segment.data(),0x10,Vec{100,200,300}); Put(f.segment.data(),0x1C,Vec{100,200,10300});
    Put(f.npcSegment.data(),0x10,Vec{200,200,300}); Put(f.npcSegment.data(),0x1C,Vec{200,200,10300});
    MakeCode(f);
}
bool Same(const Vec& actual, const Vec& expected, float epsilon = .001f) {
    for (unsigned axis = 0; axis < 3; ++axis)
        if (std::fabs(actual[axis]-expected[axis]) > epsilon) return false;
    return true;
}
void ActiveForegripMatchesNativeGeometry(Fixture& f){
    using Kind=HandsAim::ForegripModel::Kind;
    unsigned char ground[0x88]{},locator[0x6C]{},model[0x200]{},primitive[0x18]{},property[8]{},bones[12]{},modifier[0x12]{};
    WeaponParts::Definition definitions[5]{};WeaponParts::Bone rest[5]{};
    const float identity[]{0,0,1,0,1,0,1,0,0};
    auto part=[&](int index,unsigned char id,const char* name,const Vec& position){
        auto& definition=definitions[index];definition.id=id;
        std::memcpy(definition.name,name,std::strlen(name)+1);
        definition.size[0]=4;definition.size[1]=5;definition.size[2]=2;
        std::memcpy(rest[index].basis,identity,sizeof(identity));
        std::memcpy(rest[index].position,position.data(),sizeof(rest[index].position));
    };
    part(1,158,"w_bone_frame",{32,4,0});
    part(2,194,"w_bone_handguard_01",{36,8,0});
    part(3,207,"w_bone_handguard_02",{38,8,0});
    part(4,206,"w_bone_grip_02",{31,2,-1});
    const void* resources[]{primitive,property,bones,definitions,rest};
    for(unsigned i=0;i<5;++i)Pointer(f.executable,0x4C3E08+(i+1)*4,resources[i]);
    Pointer(ground,4,locator);Pointer(ground,0x6C,model);
    Put(locator,0x68,1u);Put(model,0x1FC,5u);
    Put(primitive,2,std::uint16_t{7});Put(primitive,0xC,std::uint8_t{1});Put(primitive,0x10,2u);
    Put(property,4,3u);Put(bones,4,4u);Put(bones,8,5u);
    auto* weapon=f.weapons[1].data();Pointer(weapon,0x124,ground);
    const auto previousType=f.itemType;f.itemType=6;
    float previousMain[12]{};std::memcpy(previousMain,f.mainData,sizeof(previousMain));
    const float groundTransform[]{1,0,0,0,1,0,0,0,1,2,3,4};
    std::memcpy(f.mainData,groundTransform,sizeof(groundTransform));
    const auto previousMuzzle=f.localMuzzle;f.localMuzzle={2,3,63};
    float forward[3]{},up[3]{};HandsAim::ForegripModel grip{};
    auto test=[&](Kind kind,const Vec& center,const Vec& halfSize=Vec{2,5,4}){
        const bool found=HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,
            nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&grip)&&grip.kind==kind&&
            Same({grip.center[0],grip.center[1],grip.center[2]},center)&&Same({grip.halfSize[0],grip.halfSize[1],grip.halfSize[2]},halfSize);
        if(!found)std::fprintf(stderr,"type %d grip kind %d point %.4f %.4f %.4f half-size %.4f %.4f %.4f\n",
            f.itemType,static_cast<int>(grip.kind),grip.center[0],grip.center[1],grip.center[2],grip.halfSize[0],grip.halfSize[1],grip.halfSize[2]);
        Require(found,
            "real visible part selects its own mesh projected through a rotated and translated native model root");
    };
    Put(weapon,0x15C,2u);Put(weapon,0x160,158u);Put(weapon,0x164,194u);
    test(Kind::Handguard,{2,11,40});
    Put(weapon,0x164,207u);test(Kind::Handguard,{2,11,42});
    Put(weapon,0x15C,3u);Put(weapon,0x168,206u);test(Kind::Vertical,{2.055f,4.5f,35.6f},{1.20f,1.25f,2.25f});
    Put(weapon,0x15C,2u);test(Kind::Handguard,{2,11,42});
    f.itemType=33;Put(model,0x1FC,2u);test(Kind::Handguard,{3.23f,11.13f,38},{2.34f,1,1});
    f.itemType=4;Put(model,0x1FC,5u);
    part(2,211,"w_bone_grip_wood_01",{20,6,0});part(3,212,"w_bone_grip_wood_02",{17,7,0});
    Put(weapon,0x164,211u);test(Kind::Handguard,{2,9.10f,37},{2.92f,1,1});
    Put(weapon,0x164,212u);test(Kind::Handguard,{2,8.98f,37},{2.94f,1,1});
    f.itemType=5;
    part(2,186,"w_bone_barrel_01",{37,9,0});part(3,187,"w_bone_short_barrel",{33,8,0});
    Put(weapon,0x164,186u);
    test(Kind::Handguard,{2.84f,15.80f,39.f},{1.20f,.95f,4.f});
    Pointer(ground,0x84,modifier);Put(modifier,0x10,std::uint16_t{5});
    Put(modifier,4,1u<<2);
    test(Kind::Handguard,{2.84f,15.63f,36.f},{1.20f,1.11f,3.f});
    Put(modifier,4,1u<<3);
    test(Kind::Handguard,{2.84f,15.80f,39.f},{1.20f,.95f,4.f});
    Pointer(ground,0x84,nullptr);Put(weapon,0x164,160u);
    test(Kind::Handguard,{2.84f,15.69f,37.5f},{1.20f,1.f,2.f});
    f.itemType=25;test(Kind::Handguard,{2.2f,11.88f,38.f},{1.55f,1,1});std::uint32_t variant=0;
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,
        nullptr,nullptr,nullptr,nullptr,&variant)&&variant==WeaponGrip::Variant(nullptr,0),
        "fixed-stock guns have an address-independent key for saved per-stock calibration");
    f.itemType=previousType;f.localMuzzle=previousMuzzle;
    std::memcpy(f.mainData,previousMain,sizeof(previousMain));
    Pointer(weapon,0x124,nullptr);Put(weapon,0x15C,21u);
}
void HeldAutomaticRecovery(Fixture& f,const HandsAim::Ray rays[2]) {
    const auto player=reinterpret_cast<uintptr_t>(f.player.data());
    auto publish=[&](unsigned mask){HandsAim::Publish(player,rays,true,GetTickCount(),mask);};
    const auto state=reinterpret_cast<bool(__thiscall*)(void*,unsigned,void*)>(f.executable+0x114C70);
    f.burstAmmo+=100;
    for(int h=0;h<2;++h){Put(f.weapons[h].data(),0xA8,4u);Put(f.weapons[h].data(),0x94,15);Put(f.weapons[h].data(),0x98,static_cast<unsigned char>(1));}
    publish(3);HandsAim::UpdateTriggers(3);
    for(int pass=0;pass<10;++pass){
        // Simulate native shared input idling a gun while both VR index
        // triggers are still pressed. Recover its own native full-auto burst.
        const auto starts=f.nativeStarts;
        state(f.weapons[0].data(),1,nullptr);state(f.weapons[1].data(),1,nullptr);
        publish(3);HandsAim::UpdateTriggers(3);
        Require(f.nativeStarts==starts+2&&Get<unsigned>(f.weapons[0].data(),0x9C)==15&&
            Get<unsigned>(f.weapons[1].data(),0x9C)==15,"both held automatics recover native full-magazine bursts after shared input idle");
        HandsAim::UpdateTriggers(3);
        Require(f.nativeStarts==starts+2,"ongoing automatic bursts are not restarted each safe-phase tick");
    }
    for(int h=0;h<2;++h)Put(f.weapons[h].data(),0xA8,1u);
    state(f.weapons[0].data(),1,nullptr);state(f.weapons[1].data(),1,nullptr);
    const auto semiStarts=f.nativeStarts;publish(3);HandsAim::UpdateTriggers(3);
    Require(f.nativeStarts==semiStarts,"held semi-auto remains edge-triggered after native burst completion");
    publish(0);HandsAim::UpdateTriggers(0);
}
void EmptyShieldTrigger(Fixture& f) {
    const auto player=reinterpret_cast<uintptr_t>(f.player.data());
    unsigned char captive[0x9DA]{};
    uintptr_t table[0x124/4]{};
    table[0x120/4]=reinterpret_cast<uintptr_t>(f.executable)+0xE7770;
    Pointer(captive,0,table);
    Put(captive,0x9D9,static_cast<unsigned char>(4));
    const auto left=Get<int>(f.weapons[0].data(),0x94),right=Get<int>(f.weapons[1].data(),0x94);
    Put(f.weapons[0].data(),0x94,1);
    Put(f.weapons[1].data(),0x94,0);
    Require(HandsAim::SuppressEmptyShieldTrigger(player,3)==3,"ordinary empty trigger retains native handling");
    Pointer(f.player.data(),0x1050,captive);
    Require(HandsAim::SuppressEmptyShieldTrigger(player,3)==1,"a live shield suppresses only the empty hand");
    Put(f.weapons[0].data(),0x94,0);
    Require(HandsAim::SuppressEmptyShieldTrigger(player,1)==0,"empty trigger guard respects either hand");
    Put(captive,0x9D9,static_cast<unsigned char>(0));
    Require(HandsAim::SuppressEmptyShieldTrigger(player,3)==3,"an unlinked captive cannot suppress firing");
    Pointer(f.player.data(),0x1050,nullptr);
    Put(f.weapons[0].data(),0x94,left);
    Put(f.weapons[1].data(),0x94,right);
}
void DirectTriggerEdges(Fixture& f,const HandsAim::Ray rays[2]) {
    const uintptr_t player=reinterpret_cast<uintptr_t>(f.player.data());
    auto publish=[&](unsigned mask){HandsAim::Publish(player,rays,true,GetTickCount(),mask);};
    auto nativeRightInput=[&](bool down){
        const auto state=reinterpret_cast<bool (__thiscall*)(void*,unsigned,void*)>(f.executable+0x114C70);
        state(f.weapons[1].data(),down?8u:1u,nullptr);
    };
    f.burstAmmo+=20;const unsigned starts=f.nativeStarts,ends=f.nativeEnds,shots=f.nativeShots,ammo=f.ammo;
    publish(0);HandsAim::UpdateTriggers(3);
    Require(f.nativeStarts==starts+2,
        "safe-phase edges start both hands before native sustained right input polling");
    nativeRightInput(true);
    Require(f.nativeStarts==starts+2&&f.nativeShots==shots&&f.ammo==ammo,
        "native right input does not duplicate an already accepted direct edge or call raw FireRound");
    for(unsigned h=0;h<2;++h)Require(Get<unsigned>(f.weapons[h].data(),0x4C)==8&&Get<unsigned char>(f.weapons[h].data(),0xA3)==1,
        "custom Silverballer and ordinary weapons enter native firing state with owned animation/event flag");
    for(int tick=0;tick<4;++tick){HandsAim::UpdateTriggers(3);nativeRightInput(true);}
    Require(f.nativeStarts==starts+2&&Get<unsigned>(f.weapons[1].data(),0x4C)==8,
        "held native right input retains firing state without restarting burst or repeating a semiauto edge");
    publish(1);HandsAim::UpdateTriggers(1);
    Require(f.nativeEnds==ends+1&&f.endPerWeapon[1]==1&&Get<unsigned>(f.weapons[0].data(),0x9C)==1&&
        Get<unsigned>(f.weapons[1].data(),0x9C)==0,"releasing right independently ends right burst and preserves held left gun");
    publish(0);HandsAim::UpdateTriggers(0);HandsAim::UpdateTriggers(0);
    Require(f.nativeEnds==ends+2&&f.endPerWeapon[0]==1,"last released left index trigger ends burst exactly once");
    for(unsigned h=0;h<2;++h)Require(Get<unsigned>(f.weapons[h].data(),0x4C)==1&&Get<unsigned char>(f.weapons[h].data(),0xA3)==0,
        "released weapon returns to native idle and clears its firing flag");
    HandsAim::Publish(player,rays,false,GetTickCount(),3);HandsAim::UpdateTriggers(3);
    Require(f.nativeStarts==starts+2,"disabled VR never starts controller-native weapons");
    HandsAim::Publish(player,rays,true,GetTickCount()-101,3);HandsAim::UpdateTriggers(3);
    Require(f.nativeStarts==starts+2,"stale headset/controller frame never starts a burst");
    HandsAim::Ray lost[2]{rays[0],rays[1]};lost[0].active=lost[1].active=false;
    HandsAim::Publish(player,lost,true,GetTickCount(),3);HandsAim::UpdateTriggers(3);
    Require(f.nativeStarts==starts+2,"inactive rays from missing headset tracking never start bursts");
    publish(1);HandsAim::UpdateTriggers(1);
    Require(f.nativeStarts==starts+3,"left hand alone starts independently of right-hand native LMB dispatch");
    HandsAim::Publish(player,lost,true,GetTickCount(),0);HandsAim::UpdateTriggers(0);
    Require(f.nativeEnds==ends+3,"tracking loss stops a previously active left native burst");
    publish(1);HandsAim::UpdateTriggers(1);
    Require(f.nativeStarts==starts+4,"fresh left edge recovers after a released tracking gate");
    publish(0);HandsAim::UpdateTriggers(0);
    const unsigned beforeSwap=f.nativeStarts;f.playerWeapon[0]=2;
    // Runtime clears its FireMask until a held trigger is released after
    // item/generation changes. It supplies that mask to BOTH publish and tick.
    publish(0);HandsAim::UpdateTriggers(0);
    Require(f.nativeStarts==beforeSwap&&f.startPerWeapon[2]==1,
        "runtime neutral mask prevents held trigger from auto-firing a newly equipped gun");
    f.playerWeapon[0]=0;publish(0);HandsAim::UpdateTriggers(0);
    publish(2);HandsAim::UpdateTriggers(2);nativeRightInput(true);const unsigned beforeDisable=f.nativeEnds;
    HandsAim::Clear();HandsAim::UpdateTriggers(0);
    Require(f.nativeEnds==beforeDisable+1&&Get<unsigned>(f.weapons[1].data(),0x9C)==0,
        "explicit disable stops actual held native weapon on game thread");
    Require(f.nativeShots==shots&&f.ammo==ammo,"trigger adapter delegates ammo and projectiles to native events");
    publish(2);HandsAim::UpdateTriggers(2);nativeRightInput(true);
    Put(f.weapons[1].data(),0x4C,unsigned{32});Put(f.weapons[1].data(),0xA1,static_cast<unsigned char>(1));
    publish(0);HandsAim::UpdateTriggers(0);
    Require(Get<unsigned>(f.weapons[1].data(),0x4C)==32&&Get<unsigned char>(f.weapons[1].data(),0xA1)==1,
        "releasing index during native reload ends only its old burst without cancelling reload state");
    const unsigned beforeBusyStart=f.nativeStarts;
    publish(2);HandsAim::UpdateTriggers(2);
    const auto diagnostic=HandsAim::Snapshot();
    Require(f.nativeStarts==beforeBusyStart&&diagnostic.triggerReason[1]==3&&diagnostic.triggerState[1]==32&&
        diagnostic.triggerType[1]==f.itemType,"busy weapon start is refused with native state/type diagnostic");
    Put(f.weapons[1].data(),0xA1,static_cast<unsigned char>(0));Put(f.weapons[1].data(),0xA3,static_cast<unsigned char>(0));
    Put(f.weapons[1].data(),0x4C,unsigned{1});publish(0);HandsAim::UpdateTriggers(0);
    publish(2);HandsAim::UpdateTriggers(2);nativeRightInput(true);
    nativeRightInput(false);const unsigned afterNativeRelease=f.nativeEnds;
    publish(0);HandsAim::UpdateTriggers(0);
    Require(f.nativeEnds==afterNativeRelease,
        "right LMB release already handled by native input is not ended twice by controller adapter");
    publish(0);HandsAim::PublishTriggerMask(2);nativeRightInput(true);
    const unsigned nativeFirstCalls=f.nativeStateCalls,nativeFirstStarts=f.nativeStarts;
    HandsAim::UpdateTriggers(2);
    Require(f.nativeStateCalls==nativeFirstCalls&&f.nativeStarts==nativeFirstStarts&&
        HandsAim::Snapshot().triggerReason[1]==5,
        "native-first right startup is adopted without a duplicate SetState call");
    publish(0);HandsAim::UpdateTriggers(0);
    HandsAim::Publish(player,rays,true,GetTickCount()-101,0);
    const unsigned beforeStaleAuthorization=f.nativeStarts;
    HandsAim::PublishTriggerMask(2);
    const auto start=reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x1125B0);
    start(f.weapons[1].data());
    Require(f.nativeStarts==beforeStaleAuthorization&&!HandsAim::Ready(1),
        "worker trigger permission cannot refresh an expired ray or bypass tracking freshness");
}
void W2000SinglePress(Fixture& f,const HandsAim::Ray rays[2]){
    const auto player=reinterpret_cast<uintptr_t>(f.player.data());
    const auto state=reinterpret_cast<bool(__thiscall*)(void*,unsigned,void*)>(f.executable+0x114C70);
    const auto publish=[&](unsigned mask){HandsAim::Publish(player,rays,true,GetTickCount(),mask);};
    publish(0);HandsAim::UpdateTriggers(0);f.itemType=4;f.burstAmmo+=20;
    for(unsigned h=0;h<2;++h){
        Put(f.weapons[h].data(),0xA8,4u);Put(f.weapons[h].data(),0x94,15);
        Put(f.weapons[h].data(),0x98,static_cast<unsigned char>(1));
        state(f.weapons[h].data(),1,nullptr);const auto before=f.nativeStarts;
        publish(1u<<h);HandsAim::UpdateTriggers(1u<<h);
        Require(f.nativeStarts==before+1&&Get<unsigned>(f.weapons[h].data(),0x9C)==1&&Get<unsigned>(f.weapons[h].data(),0xA8)==4,
            "W2000 delegates one round to native burst calculation and restores weapon operation in either hand");
        for(unsigned i=0;i<5;++i){state(f.weapons[h].data(),1,nullptr);state(f.weapons[h].data(),8,nullptr);HandsAim::UpdateTriggers(1u<<h);}
        Require(f.nativeStarts==before+1,"native idle/restart while holding W2000 cannot start another burst");
        // Release and repress can arrive between game-thread safe-phase ticks.
        HandsAim::PublishTriggerMask(0);HandsAim::PublishTriggerMask(1u<<h);
        state(f.weapons[h].data(),1,nullptr);state(f.weapons[h].data(),8,nullptr);
        Require(f.nativeStarts==before+2&&Get<unsigned>(f.weapons[h].data(),0x9C)==1,"a new W2000 trigger press can fire immediately without a cooldown timer");
        // Emulate a native FireEnd that has not finished its asynchronous
        // state-8 event when the next physical press arrives.
        HandsAim::UpdateTriggers(1u<<h);
        HandsAim::PublishTriggerMask(0);HandsAim::PublishTriggerMask(1u<<h);
        const auto pendingStarts=f.nativeStarts;
        HandsAim::UpdateTriggers(1u<<h);
        Require(f.nativeStarts==pendingStarts+1,"new W2000 press re-arms an old native firing state instead of being swallowed");
        HandsAim::UpdateTriggers(1u<<h);
        Require(f.nativeStarts==pendingStarts+1,"holding that new press cannot repeat the W2000 burst");
        publish(0);HandsAim::UpdateTriggers(0);Put(f.weapons[h].data(),0xA8,1u);
    }
    f.itemType=2;
}
} // namespace

int main() {
    Fixture f; fixture = &f; Prepare(f);
    Require(MH_Initialize() == MH_OK,"initialize MinHook");
    // Guard failure must leave every entry untouched, and allow a corrected retry.
    f.executable[0x114C70+12]^=1;
    Require(!HandsAim::Install(reinterpret_cast<uintptr_t>(f.executable)),"reject modified native weapon-state signature before hooking");
    f.executable[0x114C70+12]^=1;
    f.executable[0x10FBE0+16]^=1;
    Require(!HandsAim::Install(reinterpret_cast<uintptr_t>(f.executable)),"reject modified native fire-end signature");
    Require(f.executable[0x10FB10]==0x8B&&f.executable[0x1125B0]==0x56,"fire-end guard failure cannot install a partial trigger adapter");
    f.executable[0x10FBE0+16]^=1;
    f.executable[0x1125B0+19]^=1;
    Require(!HandsAim::Install(reinterpret_cast<uintptr_t>(f.executable)),"reject modified native fire-start signature");
    Require(f.executable[0x10FB10]==0x8B&&f.executable[0x1142F0]==0xA1,
        "failed fire-start signature cannot partially install aim hooks");
    f.executable[0x1125B0+19]^=1;
    f.executable[0x25AFE0] ^= 1;
    Require(!HandsAim::Install(reinterpret_cast<uintptr_t>(f.executable)),"reject modified native ray signature");
    f.executable[0x25AFE0] ^= 1;
    Require(HandsAim::Install(reinterpret_cast<uintptr_t>(f.executable)),"install all checked native aim hooks");
    const auto fire = reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x1142F0);
    const auto fireStart = reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x1125B0);
    const auto setTarget = reinterpret_cast<void (__thiscall*)(void*,const float*)>(f.executable+0x10FB10);
    const auto segment = reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x25AFE0);
    const auto scope = reinterpret_cast<bool (__thiscall*)(void*)>(f.executable+0x1F1810);
    HandsAim::Ray active[2] = {{{-20,30,40},{0,1,0},true},{{20,30,40},{1,0,0},true}};
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    Require(HandsAim::Ready(0) && HandsAim::Ready(1),"both independent tracked gun rays ready");
    HandsAim::Ray scopeRay{};
    Require(HandsAim::ReadScopeRay(reinterpret_cast<uintptr_t>(f.player.data()),reinterpret_cast<uintptr_t>(f.weapons[1].data()),scopeRay)&&
        Same({scopeRay.origin[0],scopeRay.origin[1],scopeRay.origin[2]},f.muzzle[1])&&Same({scopeRay.direction[0],scopeRay.direction[1],scopeRay.direction[2]},{1,0,0}),
        "optic ray uses exact native muzzle and physical projectile direction");
    Require(HandsAim::ReadScopeRay(reinterpret_cast<uintptr_t>(f.player.data()),reinterpret_cast<uintptr_t>(f.weapons[0].data()),scopeRay)&&
        Same({scopeRay.origin[0],scopeRay.origin[1],scopeRay.origin[2]},f.muzzle[0])&&Same({scopeRay.direction[0],scopeRay.direction[1],scopeRay.direction[2]},{0,1,0}),
        "left optic ray uses the left muzzle and left physical projectile direction");
    Require(!HandsAim::ReadScopeRay(reinterpret_cast<uintptr_t>(f.player.data()),reinterpret_cast<uintptr_t>(f.weapons[2].data()),scopeRay),
        "optic reader never adopts a foreign weapon");
    fireStart(f.weapons[1].data());
    Require(f.nativeStarts == 1 && Get<unsigned>(f.weapons[1].data(),0x9C) == 1,
            "selected tracked hand starts the native burst normally");
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),2);
    Put(f.weapons[0].data(),0xA0,static_cast<unsigned char>(1));
    fireStart(f.weapons[0].data());
    const unsigned maskShots = f.nativeShots; fire(f.weapons[0].data());
    Require(f.nativeStarts == 1 && f.nativeShots == maskShots &&
            Get<unsigned char>(f.weapons[0].data(),0xA0) == 1,
            "per-hand fire mask blocks unselected hand before burst state and projectile activation");
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    const Vec before = Get<Vec>(f.weapons[1].data(),0x84);
    fire(f.weapons[1].data());
    Require(Same(f.shotDirection,{1,0,0}),"native projectile target follows controller yaw with camera unchanged");
    Require(Same(f.shotOrigin,f.muzzle[1]),"scoped VR shot starts at actual native muzzle");
    Require(Same(f.camera,{1000,2000,3000}) && scope(f.player.data()),"VR shot preserves camera and scope state elsewhere");
    Require(f.nestedScopeUnchanged,"nested native scope queries inside shot keep their original value");
    Require(Same(Get<Vec>(f.weapons[1].data(),0x84),before),"temporary shot target restored after native fire");
    Require(f.ammo == 6 && f.observedSpeed == f.speed && f.observedPrecision == f.precision &&
            f.observedRange == f.range,"ammo, spread, velocity and range remain native");
    Put(f.weapons[1].data(),0xBC,77u);
    HandsAim::SetCasingGuardForTests(+[](std::uint32_t player,std::uint32_t weapon)->BOOL{
        Require(player==reinterpret_cast<uintptr_t>(fixture->player.data()),"casing query preserves actual player identity");
        return weapon==reinterpret_cast<uintptr_t>(fixture->weapons[1].data());
    });
    const unsigned savedAmmo=f.ammo;fire(f.weapons[1].data());f.ammo=savedAmmo;
    Require(!f.observedCartridge&&Get<unsigned>(f.weapons[1].data(),0xBC)==77,
        "managed shot disables only native casing creation inside FireRound and restores weapon sample afterward");
    HandsAim::SetCasingGuardForTests(nullptr);fire(f.weapons[1].data());f.ammo=savedAmmo;
    Require(f.observedCartridge==77&&Get<unsigned>(f.weapons[1].data(),0xBC)==77,
        "missing or stale reload permission leaves the original native casing untouched");
    Put(f.weapons[0].data(),0x94,7);Put(f.weapons[0].data(),0xD8,static_cast<unsigned char>(1));
    // Match the real Silverballer call chain: updater -> custom virtual
    // FireRound -> hooked base FireRound -> updater decrements afterward.
    unsigned char customRound[]{0x56,0x57,0x8B,0xF1,0xE8,0,0,0,0,0x5F,0x5E,0xC3};
    const std::int32_t baseRelative=0x1142F0-0x24E3C9;
    std::memcpy(customRound+5,&baseRelative,4);
    std::memcpy(f.executable+0x24E3C0,customRound,sizeof(customRound));
    unsigned char updater[]{0x51,0xE8,0,0,0,0,0x59,0xFF,0x89,0x94,0,0,0,0xC3};
    const std::int32_t customRelative=0x24E3C0-0x114B61;
    std::memcpy(updater+2,&customRelative,4);
    std::memcpy(f.executable+0x114B5B,updater,sizeof(updater));
    const auto nativeUpdate=reinterpret_cast<void(__thiscall*)(void*)>(f.executable+0x114B5B);
    const auto beforeWrapperAmmo=f.ammo;
    nativeUpdate(f.weapons[0].data());
    Require(Get<int>(f.weapons[0].data(),0x94)==6,"custom Silverballer wrapper spends exactly one round after the hook returns");
    Require(Same(f.shotDirection,{0,1,0}),"dual wield left shot uses left controller pitch");
    Put(f.weapons[0].data(),0x94,1);nativeUpdate(f.weapons[0].data());
    Require(Get<int>(f.weapons[0].data(),0x94)==0,"last native custom round reaches zero without a second hook debit or negative count");
    f.ammo=beforeWrapperAmmo-1;
    Put(f.weapons[0].data(),0xD8,static_cast<unsigned char>(0));
    const Vec mouse = {100,200,300}; setTarget(f.weapons[1].data(),mouse.data());
    Require(Same(Get<Vec>(f.weapons[1].data(),0x84),{-10+10000,25,30}),"native SetTarget ignores mouse worldpoint for tracked weapon");
    const auto npcBefore = Get<Vec>(f.weapons[2].data(),0x84);
    setTarget(f.weapons[2].data(),mouse.data());
    Require(Same(Get<Vec>(f.weapons[2].data(),0x84),mouse),"NPC weapon target untouched");
    const unsigned npcShotCount = f.nativeShots;
    fire(f.weapons[2].data());
    Require(f.nativeShots == npcShotCount+1 && Same(f.shotTarget,mouse),
            "NPC native firing keeps its own target and is never blocked by VR");
    f.weaponTable[0x274/4]=reinterpret_cast<uintptr_t>(&AmmoTemplate);
    f.laserTable[0x310/4]=reinterpret_cast<uintptr_t>(&HasLaser);
    Pointer(f.menu.data(),0,f.laserTable.data());f.laserUpgrade=true;
    Put(f.segment.data(),4,float{4000});
    Put(f.segment.data(),0x28,float{17}); Put(f.segment.data(),0xC,DWORD{1});
    Put(f.segment.data(),0x44,DWORD{42}); Put(f.segment.data(),0x48,DWORD{42});
    Put(f.segment.data(),8,static_cast<unsigned char>(0));Put(f.segment.data(),9,static_cast<unsigned char>(1));Put(f.segment.data(),10,static_cast<unsigned char>(1));
    segment(f.segment.data());
    Require(Same(f.rayStart,f.muzzle[1]) && Same(f.rayEnd,{-10+10000,25,30}),"actual collision ray follows same muzzle and controller direction");
    Require(Same(Get<Vec>(f.segment.data(),0x2C),{115,25,30}),"native hitpoint feeds per-eye reticle and actor targeting");
    Require(Get<DWORD>(f.segment.data(),0xC)==0&&Get<uintptr_t>(f.segment.data(),0x48)==reinterpret_cast<uintptr_t>(f.npc.data()),
        "fresh native collision metadata belongs to the newly queried ray");
    const auto otherBefore = f.npcSegment; segment(f.npcSegment.data());
    CameraAim::Targets reticleTargets{};reticleTargets.bytes=sizeof(reticleTargets);reticleTargets.version=CameraAim::Version;
    Require(HandsAim::ReadReticles(&reticleTargets)&&reticleTargets.validMask==3&&
        Same({reticleTargets.world[0][0],reticleTargets.world[0][1],reticleTargets.world[0][2]},{10,145,30})&&
        Same({reticleTargets.world[1][0],reticleTargets.world[1][1],reticleTargets.world[1][2]},{115,25,30}),
        "dual reticles retain both native collision hits independently of the primary segment");
    Require(reticleTargets.laserMask==3,"purchased laser supplies both surface targets for independent guns");
    Require(Get<unsigned char>(f.segment.data(),8)==0&&Get<unsigned char>(f.segment.data(),9)==1&&Get<unsigned char>(f.segment.data(),10)==1,
        "independent queries preserve the native owner cadence flags");
    Require(Same(Get<Vec>(f.npcSegment.data(),0x10),Get<Vec>(otherBefore.data(),0x10)),"other collision segments keep their origins");
    f.hit = false;f.shortMiss=true; segment(f.segment.data());
    HandsAim::ReadReticles(&reticleTargets);
    Require(!reticleTargets.laserMask,"no-hit ray never places a purchased laser dot in empty space");
    f.laserUpgrade=false;
    Vec contracted=fixture->rayEnd;for(unsigned a=0;a<3;++a)contracted[a]=f.rayStart[a]+.5f*(f.rayEnd[a]-f.rayStart[a]);
    Require(Same(Get<Vec>(f.segment.data(),0x2C),contracted),"contracted native miss endpoint is retained without becoming a false laser hit");
    f.shortMiss=false;
    f.playerWeapon[0]=1;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    segment(f.segment.data());
    Require(HandsAim::ReadReticles(&reticleTargets)&&reticleTargets.validMask==2,
        "one two-handed rifle shared by the slots has only one reticle");
    f.playerWeapon[0]=0;active[0].active=false;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());segment(f.segment.data());
    Require(HandsAim::ReadReticles(&reticleTargets)&&reticleTargets.validMask==2,"lost left controller removes secondary reticle");
    active[0].active=true;HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    const unsigned priorShots = f.nativeShots;
    active[0].active = false;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    fire(f.weapons[0].data());
    Require(f.nativeShots == priorShots && !HandsAim::Ready(0) && HandsAim::Ready(1),"missing left tracking blocks only left round");
    fireStart(f.weapons[0].data());
    Require(f.nativeStarts == 1,"tracking loss blocks native burst start before state changes");
    active[1].direction[0] = 0; active[1].direction[2] = 1;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    fire(f.weapons[1].data());
    Require(Same(f.shotDirection,{0,0,1}),"pure controller pitch/yaw change immediately reaches native bullet argument");
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount()-101);
    const unsigned staleShots = f.nativeShots; fire(f.weapons[1].data());
    Require(f.nativeShots == staleShots && !HandsAim::Ready(1),"expired tracking blocks shot rather than old mouse fallback");
    fireStart(f.weapons[1].data());Require(f.nativeStarts==1,"expired tracking cannot start native burst/ammo events");
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    Put(f.gui.data(),0x31C,DWORD{1}); fire(f.weapons[1].data());
    Require(f.nativeShots == staleShots,"menus cannot cause VR native rounds");
    fireStart(f.weapons[1].data());Require(f.nativeStarts==1,"menus cannot start native burst/ammo events");
    Put(f.gui.data(),0x31C,DWORD{0}); Put(f.engine.data(),0xBC,static_cast<unsigned char>(1));
    fire(f.weapons[1].data()); Require(f.nativeShots == staleShots,"paused game blocks firing");
    Put(f.engine.data(),0xBC,static_cast<unsigned char>(0));
    active[1].direction[2] = NAN;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    fire(f.weapons[1].data()); Require(f.nativeShots == staleShots,"invalid ray never reaches projectile argument");
    float forward[3]{}, up[3]{}; uintptr_t gripWeapon = 0; unsigned primitive = 0;
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,&gripWeapon,&primitive),
            "native local attachment and projectile-align grip available");
    // Independent axis reference: align forward +X -> attachment right +X;
    // align up +Z -> attachment forward +Y. No pose state participates.
    Require(Same({forward[0],forward[1],forward[2]},{1,0,0}) &&
            Same({up[0],up[1],up[2]},{0,1,0}) && primitive == 31 &&
            gripWeapon == reinterpret_cast<uintptr_t>(f.weapons[1].data()),
            "muzzle frame composes in native attachment space independently of wrist animation");
    Require(f.mainTransformCalls==0,"grip uses registered attachment and never re-solves an animated main transform");
    std::memcpy(f.mainData,f.attachmentBasis,sizeof(f.attachmentBasis));
    f.localMuzzle={20,0,0};
    float weaponReach=0,modelGrip[3]{};
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,nullptr,nullptr,nullptr,modelGrip,nullptr,&weaponReach),
        "native grip exposes muzzle clearance length");
    float distance=0;for(unsigned a=0;a<3;++a)distance+=(f.localMuzzle[a]-modelGrip[a])*(f.localMuzzle[a]-modelGrip[a]);
    Require(std::fabs(weaponReach-std::sqrt(distance))<.001f,"weapon clearance uses the current native muzzle and registered grip");
    {
        const auto type=f.itemType;f.itemType=22;
        float frame[9]{},handle[3]{};
        for(unsigned hand:{0u,1u}){
            float pivot[3]{};
            Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),hand,forward,up,
                nullptr,nullptr,frame,pivot),"Air Rifle keeps each hand's registered pivot");
            for(unsigned a=0;a<3;++a)f.mainData[9+a]=pivot[a]+3*frame[a];
            Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),hand,forward,up,
                nullptr,nullptr,frame,nullptr,nullptr,nullptr,nullptr,handle),"Air Rifle authored handle is readable in both hands");
            Require(std::fabs(handle[2]-3)<.001f,"visual trigger wrist follows the Air Rifle's authored handle");
        }
        f.mainData[9]=modelGrip[0]+20;
        Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,
            nullptr,nullptr,frame,nullptr,nullptr,nullptr,nullptr,handle)&&Same({handle[0],handle[1],handle[2]},{0,0,0}),
            "bad handle offsets leave native aiming intact");
        f.mainData[9]=f.mainData[10]=f.mainData[11]=0;f.itemType=type;
    }

    const float longGunLocator[9]={0,0,1,0,1,0,1,0,0};
    std::memcpy(f.alignBasis,longGunLocator,sizeof(longGunLocator));
    const float storedLongGun[9]={1,0,0,0,1,0,0,0,-1};
    std::memcpy(f.modifier.data()+0x18+0x38+8,storedLongGun,sizeof(storedLongGun));
    // Grip up is authored along local Z for this fixture. Keep it perpendicular
    // to the native X-authored rifle bore; both must use the stored offset.
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up)&&
            Same({forward[0],forward[1],forward[2]},{0,0,-1})&&HandsAim::SnapshotGrip().barrelAxis[1]==2,
            "ninety-degree long-gun regression: X barrel, not locator Z, through actual stored attachment");
    const float rotatedMain[9]={1,0,0,0,1,0,0,0,-1};
    std::memcpy(f.mainData,rotatedMain,sizeof(rotatedMain));Put(f.weaponGeometry[1].data(),0x3C,unsigned{0x200000});
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up)&&
            Same({forward[0],forward[1],forward[2]},{0,0,-1})&&Same({up[0],up[1],up[2]},{0,1,0}),
            "authored grip-marker rotation is not applied twice to the registered owner attachment");
    const float leftStored[9]={0,0,1,0,1,0,1,0,0};
    std::memcpy(f.modifier.data()+0x18+8,leftStored,sizeof(leftStored));
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),0,forward,up)&&Same({forward[0],forward[1],forward[2]},{1,0,0}),
            "left gun reads its own registered offset rather than the right gun offset");
    Put(f.weapons[1].data(),0x15C,unsigned(3));Put(f.weapons[1].data(),0x160,unsigned(4));Put(f.weapons[1].data(),0x164,unsigned(7));Put(f.weapons[1].data(),0x168,unsigned(12));
    std::uint32_t variant=0;const std::uint32_t visible[]{4,7,12};
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,nullptr,nullptr,nullptr,nullptr,&variant)&&variant==WeaponGrip::Variant(visible,3),"native visible upgrade bones identify an address-independent weapon variant");
    Put(f.weapons[1].data(),0x15C,unsigned(21));
    Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up,nullptr,nullptr,nullptr,nullptr,&variant)&&variant==0,"invalid custom bone count retains firearm aim and declines variant selection");
    ActiveForegripMatchesNativeGeometry(f);
    f.projectileAlign = false;
    Require(!HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up),"muzzle-less tools do not use weapon grip");
    active[1].direction[2] = 1;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    fire(f.weapons[1].data());
    Require(f.nativeShots == staleShots,"absent projectile-align avoids native muzzle assertion and blocks the shot");
    f.projectileAlign = true;
    for(int itemType:{2,3,0xA,0x24,0xBA}){
        f.itemType=itemType;
        bool activeReload=false;Put(f.weapons[1].data(),0xA1,std::uint8_t{1});
        const auto geometryCalls=f.mainTransformCalls;
        Require(HandsAim::ReadReloadAnimation(reinterpret_cast<uintptr_t>(f.player.data()),activeReload)&&activeReload&&
            f.mainTransformCalls==geometryCalls,"reload ownership reads firearm flags without attachment geometry");
        Put(f.weapons[1].data(),0xA1,std::uint8_t{0});
        Require(HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),0,forward,up)&&
                HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up),
            "real Silverballer/native dual child, pickup, Browning and late revolver IDs use their own muzzle grip in either hand");
    }
    for(int itemType:{1,8,9,0x25,0x12C,0x2B}){
        f.itemType=itemType;
        bool activeReload=true;Require(!HandsAim::ReadReloadAnimation(reinterpret_cast<uintptr_t>(f.player.data()),activeReload)&&!activeReload,
            "tools, coins and melee items cannot claim firearm reload view");
        Require(!HandsAim::WeaponGrip(reinterpret_cast<uintptr_t>(f.player.data()),1,forward,up),"bomb/coin/melee with a muzzle marker cannot acquire firearm grip or reload flags");
    }
    f.itemType=2;
    Pointer(f.data.data(),0xA40,f.npc.data());
    fire(f.weapons[2].data());
    Require(f.nativeShots == staleShots,"changed current player cannot reuse previous player's ray or mouse aim");
    Pointer(f.data.data(),0xA40,f.player.data());
    const auto priorMaskStats=HandsAim::Snapshot();const unsigned priorMaskShots=f.nativeShots,priorMaskStarts=f.nativeStarts;
    f.ammo+=20;active[0].active=active[1].active=true;
    active[0].direction[0]=0;active[0].direction[1]=1;active[0].direction[2]=0;
    active[1].direction[0]=1;active[1].direction[1]=0;active[1].direction[2]=0;
    auto publishMask=[&](unsigned mask){HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),mask);};
    publishMask(1);Put(f.weapons[1].data(),0xA0,static_cast<unsigned char>(1));
    const unsigned burstBefore=f.burstAmmo,roundAmmoBefore=f.ammo;
    fireStart(f.weapons[1].data());fire(f.weapons[1].data());
    Require(f.nativeStarts==priorMaskStarts&&f.nativeShots==priorMaskShots&&f.burstAmmo==burstBefore&&f.ammo==roundAmmoBefore&&
        Get<unsigned char>(f.weapons[1].data(),0xA0)==1,"left-only trigger rejects right startup, native flags, ammunition and round");
    Require(HandsAim::Ready(0)&&HandsAim::Ready(1),"trigger selection leaves both valid controller rays ready");
    fireStart(f.weapons[0].data());fire(f.weapons[0].data());
    Require(f.nativeStarts==priorMaskStarts+1&&f.startPerWeapon[0]==1&&f.burstAmmo==burstBefore-1&&
        Same(f.shotDirection,{0,1,0}),"left-only trigger starts and fires the left native weapon");
    publishMask(2);Put(f.weapons[0].data(),0xA0,static_cast<unsigned char>(1));
    const unsigned afterLeftShots=f.nativeShots,afterLeftAmmo=f.ammo,afterLeftBurst=f.burstAmmo;
    fireStart(f.weapons[0].data());fire(f.weapons[0].data());
    Require(f.nativeStarts==priorMaskStarts+1&&f.nativeShots==afterLeftShots&&f.ammo==afterLeftAmmo&&f.burstAmmo==afterLeftBurst&&
        Get<unsigned char>(f.weapons[0].data(),0xA0)==1,"right-only trigger rejects left startup and all ammunition side effects");
    fireStart(f.weapons[1].data());fire(f.weapons[1].data());
    Require(f.nativeStarts==priorMaskStarts+2&&f.startPerWeapon[1]==2&&Same(f.shotDirection,{1,0,0}),"right-only trigger starts and fires only the right gun");
    publishMask(0);const unsigned neitherShots=f.nativeShots,neitherAmmo=f.ammo,neitherBurst=f.burstAmmo;
    for(unsigned hand=0;hand<2;++hand){fireStart(f.weapons[hand].data());fire(f.weapons[hand].data());}
    Require(f.nativeStarts==priorMaskStarts+2&&f.nativeShots==neitherShots&&f.ammo==neitherAmmo&&f.burstAmmo==neitherBurst,
        "no selected index trigger prevents both gun startups and rounds");
    const Vec npcTarget=Get<Vec>(f.weapons[2].data(),0x84);
    fireStart(f.weapons[2].data());fire(f.weapons[2].data());
    Require(f.nativeStarts==priorMaskStarts+3&&f.startPerWeapon[2]==1&&f.nativeShots==neitherShots+1&&Same(f.shotTarget,npcTarget),
        "unselected player triggers never block NPC native startup, mouse target or fire");
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount());
    for(unsigned hand=0;hand<2;++hand)fireStart(f.weapons[hand].data());
    Require(f.nativeStarts==priorMaskStarts+5&&f.startPerWeapon[0]==2&&f.startPerWeapon[1]==3,
        "legacy Publish default retains both native gun startups");
    const auto afterMaskStats=HandsAim::Snapshot();
    Require(afterMaskStats.shots==priorMaskStats.shots+2&&afterMaskStats.handShots[0]==priorMaskStats.handShots[0]+1&&
        afterMaskStats.handShots[1]==priorMaskStats.handShots[1]+1,"per-hand fire-mask statistics include only selected actual player rounds");
    const unsigned maskAddedShots=f.nativeShots-priorMaskShots;
    HandsAim::Clear();
    Require(!HandsAim::Ready(1),"disable clears readiness");
    fireStart(f.weapons[1].data());
    Require(f.nativeStarts == priorMaskStarts+6,"explicit disable restores native FireStart");
    fire(f.weapons[1].data()); Require(f.nativeShots == staleShots+maskAddedShots+1,"explicit VR disable restores native shooting");
    Require(scope(f.player.data()),"native scope query retained after shot");
    const auto stats = HandsAim::Snapshot();
    Require(stats.installed && stats.shots == 8 && stats.handShots[0] == 3 && stats.handShots[1] == 5 &&
            stats.rays == 6 && stats.targets == 1 && stats.rejected >= 5,"reported native aim counters match actual hook branches");
    EmptyShieldTrigger(f);
    DirectTriggerEdges(f,active);
    HeldAutomaticRecovery(f,active);
    W2000SinglePress(f,active);
    CameraAim::Targets fallback{};fallback.bytes=sizeof(fallback);fallback.version=CameraAim::Version;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,1);
    Require(HandsAim::ReadReticles(&fallback)&&fallback.validMask==1,
        "left-only firearm retains a direction marker when native right-hand control does not update its collision target");
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,0);
    Require(!HandsAim::ReadReticles(&fallback),"direction fallback never paints weapon markers for empty hands");
    Pointer(f.engine.data(),0x90,f.collisionRoot.data());Pointer(f.collisionRoot.data(),0,f.collisionTable.data());
    f.collisionTable[0x264/4]=reinterpret_cast<uintptr_t>(&NativeLaserCollision);
    Pointer(f.player.data(),4,f.actorGeometry.data());Put(f.actorGeometry.data(),0x3C,0x123u);
    Put(f.weaponGeometry[0].data(),0x3C,0x42u);Put(f.weaponGeometry[1].data(),0x3C,0x200002u);
    f.laserUpgrade=true;active[0].direction[0]=0;active[0].direction[1]=1;active[0].direction[2]=0;
    Sleep(17);HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,1);
    Require(HandsAim::ReadReticles(&fallback)&&fallback.laserMask==1&&Same({fallback.world[0][0],fallback.world[0][1],fallback.world[0][2]},{30,45,60})&&
        f.laserQueries==1&&f.flagsCalls==6&&Get<unsigned>(f.actorGeometry.data(),0x3C)==0x123u&&
        Get<unsigned>(f.weaponGeometry[0].data(),0x3C)==0x42u&&Get<unsigned>(f.weaponGeometry[1].data(),0x3C)==0x200002u,
        "left-only purchased laser has real surface point and restores exact owner collision flags");
    f.laserHit=false;Sleep(17);HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,1);
    Require(HandsAim::ReadReticles(&fallback)&&fallback.laserMask==0&&f.laserQueries==2&&Get<unsigned>(f.actorGeometry.data(),0x3C)==0x123u,
        "miss clears left laser dot and restores owner flags while retaining directional marker");
    f.laserHit=true;f.laserRef=0;f.laserPoint={10,2020,30};
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,1);
    Require(HandsAim::ReadReticles(&fallback)&&fallback.laserMask==1&&fallback.world[0][1]==2020,
        "distant static surface collision does not need an actor/item reference");
    f.hit=true;segment(f.segment.data());
    Require(HandsAim::ReadReticles(&fallback)&&fallback.laserMask==1&&fallback.world[0][1]==2020,
        "legacy shared segment cannot replace the private left laser surface between renders");
    f.laserHit=false;HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,1);
    Require(HandsAim::ReadReticles(&fallback)&&fallback.laserMask==0&&f.laserQueries==4,"private miss clears laser even if legacy segment retained a hit");
    Put(f.engine.data(),0xBC,static_cast<unsigned char>(1));Sleep(17);
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),active,true,GetTickCount(),0,1);
    Require(f.laserQueries==4&&!HandsAim::ReadReticles(&fallback),"paused scene never enters native collision from laser bridge");
    Put(f.engine.data(),0xBC,static_cast<unsigned char>(0));f.scoped=false;
    f.playerWeapon[0]=0;f.playerWeapon[1]=1;f.laserHit=true;
    HandsAim::Ray lateRays[2]{{{0,0,0},{0,1,0},true},{{0,0,0},{1,0,0},true}};
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),lateRays,true,GetTickCount(),0,3);
    f.muzzle[0]={-75,133,62};f.muzzle[1]={81,146,59};
    HandsNativeLaser::Frame native{};
    Require(HandsAim::ReadNativeLaserFrame(native)&&native.configured&&native.mask==3&&
        Same({native.start[0][0],native.start[0][1],native.start[0][2]},f.muzzle[0])&&
        Same({native.start[1][0],native.start[1][1],native.start[1][2]},f.muzzle[1]),
        "native laser resolves both muzzles at render time, after published animation pose");
    Require(native.end[0][1]==10133&&native.end[1][0]==10081,"each native laser uses its own controller direction");
    f.scoped=true;native={};HandsAim::ReadNativeLaserFrame(native);
    Require(native.configured&&!native.mask,"native optical scope retains stock laser suppression");f.scoped=false;
    f.playerWeapon[1]=0;f.laserUpgrade=false;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),lateRays,true,GetTickCount(),0,1);
    f.laserUpgrade=true;
    native={};HandsAim::ReadNativeLaserFrame(native);Require(native.mask==1,"left-primary gun survives duplicate native auxiliary weapon getter");
    f.laserUpgrade=false;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),lateRays,true,GetTickCount(),0,2);
    f.laserUpgrade=true;
    native={};HandsAim::ReadNativeLaserFrame(native);Require(native.mask==2,"right-primary shared gun has one native ray");
    f.playerWeapon[1]=1;
    native={};HandsAim::ReadNativeLaserFrame(native);Require(!native.mask,"weapon swap invalidates previously published native laser owner");
    f.laserUpgrade=false;HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),lateRays,true,GetTickCount(),0,3);
    native={};HandsAim::ReadNativeLaserFrame(native);Require(!native.mask,"native laser requires purchased upgrades for both weapons");
    f.laserUpgrade=true;Put(f.engine.data(),0xBC,static_cast<unsigned char>(1));
    native={};HandsAim::ReadNativeLaserFrame(native);Require(!native.mask,"native laser blocks paused geometry");
    Put(f.engine.data(),0xBC,static_cast<unsigned char>(0));
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),lateRays,true,GetTickCount(),0,1);
    Require(HandsAim::ReadReticles(&fallback)&&fallback.laserMask==1,"legacy laser exists before verified native adapter installation");
    const unsigned char displayPrefix[]{0x81,0xEC,0xE0,0,0,0,0x53,0x57,0x8B,0xF9,0x8B,0x47,0x14};
    const unsigned char submitPrefix[]{0x8B,0x41,0x54,0x83,0xC1,0x54,0x83,0xEC,0x18,0x83,0xF8,0x04,0x73,0x38};
    const unsigned char flagPrefix[]{0x8B,0x54,0x24,0x04};
    std::memcpy(f.executable+0x252270,displayPrefix,sizeof(displayPrefix));
    std::memcpy(f.executable+0x252220,submitPrefix,sizeof(submitPrefix));
    std::memcpy(f.executable+0x33FC0,flagPrefix,sizeof(flagPrefix));
    Require(HandsNativeLaser::Install(reinterpret_cast<uintptr_t>(f.executable),HandsAim::ReadNativeLaserFrame),"native laser adapter integrates with actual aim-frame getter");
    Require(HandsAim::ReadReticles(&fallback)&&!fallback.laserMask,"installed native effect suppresses duplicate screen-space laser dot");
    const auto beforeNativeQuery=f.laserQueries;
    HandsAim::Publish(reinterpret_cast<uintptr_t>(f.player.data()),lateRays,true,GetTickCount(),0,1);
    Require(f.laserQueries==beforeNativeQuery,"native effect mode never performs the old pre-IK left laser query");
    {
        std::array<unsigned char,0xD4> opticalCamera{};
        using SetState=bool(__thiscall*)(void*,unsigned,void*);
        const auto state=reinterpret_cast<SetState>(reinterpret_cast<uintptr_t>(f.executable)+0x114C70);
        Pointer(opticalCamera.data(),0,f.executable+0x38D99C);Put(opticalCamera.data(),0xD0,3);
        Pointer(f.player.data(),0xB50,opticalCamera.data());f.playerWeapon[0]=0;f.playerWeapon[1]=1;f.projectileAlign=true;
        const auto player=reinterpret_cast<uintptr_t>(f.player.data()),weapon=reinterpret_cast<uintptr_t>(f.weapons[1].data());
        HandsAim::Ray tracked[2]{{{0,0,0},{0,0,1},true},{{0,0,0},{0,0,1},true}};
        HandsAim::Publish(player,tracked,true,GetTickCount()-101,0,3);
        Require(!HandsAim::Ready(0)&&!HandsAim::Ready(1),"suspended animation expires both original firearm rays");
        const HandsAim::Ray optical{{10,20,30},{1,0,0},true};
        Require(HandsAim::PublishScopeAim(player,weapon,1,optical,GetTickCount())&&HandsAim::Ready(1)&&!HandsAim::Ready(0),
            "fresh tracked optics revive only the exact scoped hand, never the stale offhand");
        Require(HandsAim::ScopedReady(player,1)&&!HandsAim::ScopedReady(player,0)&&!HandsAim::ScopedReady(player+1,1),"only the current scoped owner can retain firearm eligibility without skeletal evaluation");
        Require(HandsAim::Snapshot().fireMask==0,"optical refresh never grants trigger permission");
        HandsAim::Ray feedback{};Require(!HandsAim::ReadScopeRay(player,weapon,feedback),"live optical aim cannot feed its rotation back into scope rendering");
        const auto beforeOptical=f.nativeShots;fire(f.weapons[1].data());Require(f.nativeShots==beforeOptical,"optical refresh alone cannot fire");
        HandsAim::PublishTriggerMask(2);fire(f.weapons[1].data());
        Require(f.nativeShots==beforeOptical+1&&Same(f.shotDirection,{1,0,0}),"accepted trigger uses fresh optical direction during animation suspension");
        Require(!HandsAim::PublishScopeAim(player,weapon,1,optical,GetTickCount()-101),"stale live optical tracking is rejected");
        Require(!HandsAim::PublishScopeAim(player,reinterpret_cast<uintptr_t>(f.weapons[0].data()),1,optical,GetTickCount()),"scope cannot revive a different hand's firearm");
        f.playerWeapon[1]=2;Require(!HandsAim::Ready(1),"a replaced firearm cannot borrow the previous scoped ray");f.playerWeapon[1]=1;
        Put(opticalCamera.data(),0xD0,2);Require(!HandsAim::PublishScopeAim(player,weapon,1,optical,GetTickCount())&&!HandsAim::Ready(1),"leaving scope immediately invalidates scoped freshness");
        Put(opticalCamera.data(),0xD0,3);Put(f.engine.data(),0xBC,static_cast<unsigned char>(1));
        Require(!HandsAim::PublishScopeAim(player,weapon,1,optical,GetTickCount()),"pause cannot renew scoped firing");
        Put(f.engine.data(),0xBC,static_cast<unsigned char>(0));
        HandsAim::Publish(player,tracked,true,GetTickCount(),0,3);
        Require(HandsAim::ReadScopeRay(player,weapon,feedback),"fresh animation restores the original independent muzzle sampling");
        f.itemType=4;f.burstAmmo+=20;state(f.weapons[1].data(),1,nullptr);Put(f.weapons[1].data(),0xA8,4u);
        const auto beforeScopedStart=f.nativeStarts;HandsAim::PublishTriggerMask(2);state(f.weapons[1].data(),8,nullptr);
        for(unsigned n=0;n<4;++n){HandsAim::PublishScopeAim(player,weapon,1,optical,GetTickCount());state(f.weapons[1].data(),1,nullptr);state(f.weapons[1].data(),8,nullptr);}
        Require(f.nativeStarts==beforeScopedStart+1,"W2000 optical freshness never restarts a held trigger or consumes a second round");
        HandsAim::PublishTriggerMask(0);f.itemType=2;Pointer(f.player.data(),0xB50,f.menu.data());
    }
    Put(f.weapons[2].data(),0x84,npcBefore);
    MH_Uninitialize(); VirtualFree(f.executable,0,MEM_RELEASE);
    if(f.nativeDebugHandler)RemoveVectoredExceptionHandler(f.nativeDebugHandler);
    VirtualFree(f.nativeDebugPage,0,MEM_RELEASE);
    std::puts("PASS controller muzzle/reticle native hooks: shot arguments, dual wield, trigger masks/startup ammo, scope, stale tracking, menus and grip");
}
