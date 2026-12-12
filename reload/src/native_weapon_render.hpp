#pragma once
#include "../../src/camera_anchor.hpp"
#include "../../src/game_address.hpp"
#include "../../hands/src/hands_math.hpp"
#include "../../src/game_signature.hpp"
#include "../../src/runtime_paths.hpp"
#include "../../src/stereo_pose_bridge.hpp"
#include "../../src/world_billboard_native.hpp"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <cmath>
#include "MinHook.h"
#include "weapon_parts.hpp"
#include "native_weapon_interior.hpp"
// Rigid weapon parts are drawn with individual object matrices. Their render
// palette is separate from Animation::Model::m_Bones when no anim is active.
namespace NativeWeaponRender {
struct State {std::uintptr_t ground=0;unsigned slide=0,longSlide=0;float delta[2][3]{};
    std::uint32_t magazineMask=0;float magazineShift[3]{};
    std::uintptr_t magazines[68]{},heldMagazine=0,seatingMagazine=0;
    std::uint32_t mechanismMask=0;WeaponParts::Bone mechanismClosed{},mechanismPose{};bool mechanismTransform=false,mechanismBindPose=false;
    std::uint32_t tick=0;bool active=false;unsigned frame=0;NativeInterior::Box interior{};};
inline State state{};inline SRWLOCK lock=SRWLOCK_INIT;
inline std::atomic<std::uint32_t> renderTick{0};
inline std::atomic<std::uint32_t> sceneTick{0},propTick{0},roundTick{0};
inline std::uintptr_t carriedScene=0,carriedSceneMesh=0,carriedProps[2]{};
inline std::atomic<std::uintptr_t> sceneLocators[2]{},propLocators[2]{},roundLocators[4]{};
inline std::uintptr_t carriedRounds[4]{};
inline std::uintptr_t executable=0;
inline std::atomic<unsigned long> slideDraws{0},magazineDraws{0},interiorDraws{0};
inline std::atomic<bool> installed{false};
using SetContext=void(__thiscall*)(void*,void*,const void*);
inline SetContext original=nullptr;
template<class T>bool Read(std::uintptr_t at,T& out){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&out,sizeof(out),&n)&&n==sizeof(out);}
inline bool Primitive(std::uint32_t handle,std::uintptr_t& out){if(handle&0x80000000u)out=handle&0x7fffffffu;
    else if(!handle||handle>0x100000||!Read(GameAddress::At(executable,0x4C3E08)+handle*4,out))return false;return out>=0x10000;}
inline bool WeaponWork(const State& value){
    if(value.magazineMask)return true;
    if(!value.active)return false;
    if(value.interior.visible||value.mechanismTransform)return true;
    for(const auto& move:value.delta)
        if(move[0]!=0||move[1]!=0||move[2]!=0)return true;
    return false;
}
inline void Publish(const State& value){
    bool work=WeaponWork(value)||value.heldMagazine||value.seatingMagazine;
    for(auto magazine:value.magazines)if(magazine){work=true;break;}
    AcquireSRWLockExclusive(&lock);
    state=value;
    renderTick.store(work?value.tick:0,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&lock);
}
inline void PublishScenePickup(std::uintptr_t object,std::uintptr_t mesh){
    std::uintptr_t locator=0,meshLocator=0;
    if(object)Read(object+4,locator);
    if(mesh)Read(mesh+4,meshLocator);
    AcquireSRWLockExclusive(&lock);
    carriedScene=object;carriedSceneMesh=mesh;
    sceneLocators[0].store(locator,std::memory_order_relaxed);
    sceneLocators[1].store(meshLocator,std::memory_order_relaxed);
    sceneTick.store(object?GetTickCount():0,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&lock);
}
inline void PublishProps(std::uintptr_t left,std::uintptr_t right){
    std::uintptr_t locators[2]{};
    if(left)Read(left+4,locators[0]);
    if(right)Read(right+4,locators[1]);
    AcquireSRWLockExclusive(&lock);
    carriedProps[0]=left;carriedProps[1]=right;
    for(unsigned h=0;h<2;++h)propLocators[h].store(locators[h],std::memory_order_relaxed);
    propTick.store(left||right?GetTickCount():0,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&lock);
}
inline void PublishCartridges(const std::uintptr_t (&objects)[4]){
    const bool active=objects[0]||objects[1]||objects[2]||objects[3];
    if(!active&&!roundTick.load(std::memory_order_relaxed))return;
    std::uintptr_t locators[4]{};
    for(unsigned i=0;i<4;++i)if(objects[i])Read(objects[i]+4,locators[i]);
    AcquireSRWLockExclusive(&lock);
    for(unsigned i=0;i<4;++i){
        carriedRounds[i]=objects[i];
        roundLocators[i].store(locators[i],std::memory_order_relaxed);
    }
    roundTick.store(active?GetTickCount():0,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&lock);
}
inline void Rebase(WeaponParts::Bone& output,const WeaponParts::Bone& from,const WeaponParts::Bone& to){
    const auto rotate=[&](float vector[3]){
        float local[3]{};
        for(unsigned i=0;i<3;++i)for(unsigned a=0;a<3;++a)local[i]+=vector[a]*from.basis[(2-i)*3+a];
        WeaponParts::Vector(local,to.basis,vector);
    };
    for(unsigned row=0;row<3;++row)rotate(output.basis+row*3);
    for(unsigned a=0;a<3;++a)output.position[a]-=from.position[a];
    rotate(output.position);
    for(unsigned a=0;a<3;++a)output.position[a]+=to.position[a];
}
inline bool WriteMatrix(std::uintptr_t context,const WeaponParts::Bone& pose){
    SIZE_T written=0;
    return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(context+0x2C),&pose,sizeof(pose),&written)&&written==sizeof(pose);
}
inline bool ApplyMagazinePose(std::uintptr_t entry,std::uintptr_t context,std::uintptr_t locator,std::uintptr_t object){
    std::uintptr_t owner=0;WeaponParts::Bone queued{},rigid{},current{};
    if(!Read(object+4,owner)||owner!=locator||!Read(entry+0x48,queued)||!Read(context+0x2C,rigid)||
       !ReadActorWorldRoot(object,[](auto at,auto& value){return Read(at,value);},current.basis,current.position,false)||
       !HandsMath::Detail::Orthonormal(queued.basis,false)||!HandsMath::Detail::Orthonormal(current.basis,false)||
       !HandsMath::Detail::Finite(queued.position,3)||!HandsMath::Detail::Finite(rigid.basis,9)||
       !HandsMath::Detail::Finite(rigid.position,3))return false;
    // The first eye can use a render entry queued before ModelSpace finalized
    // the wrist or receiver. Bring the rigid part into the current item's frame,
    // while retaining the submesh's authored offset and inverse bind.
    Rebase(rigid,queued,current);
    return WriteMatrix(context,rigid);
}
inline void TraceSceneDraw(std::uintptr_t object,std::uintptr_t entry,std::uintptr_t context,std::uint32_t now){
    static FILE* log=RuntimePaths::OpenLog(RuntimePaths::TraceFromFile(
        RuntimePaths::ModuleFile(reinterpret_cast<const void*>(&TraceSceneDraw)),L"held-scene-draw.log"));
    if(!log)return;
    const auto stereo=StereoPoseBridge::Current(now);
    if(!stereo.enabled||stereo.eye>1)return;
    struct Drawn {std::uint32_t pair=0;std::uintptr_t objects[4]{};};
    static thread_local Drawn seen[2]{};
    auto& eye=seen[stereo.eye];
    if(eye.pair!=stereo.pair)eye={stereo.pair,{}};
    for(auto value:eye.objects)if(value==object)return;
    auto* slot=std::find(std::begin(eye.objects),std::end(eye.objects),std::uintptr_t{0});
    if(slot==std::end(eye.objects))return;
    *slot=object;
    WeaponParts::Bone queued{},actual{};
    if(Read(entry+0x48,queued)&&Read(context+0x2C,actual))
        RuntimePaths::Print(log,"tick=%lu pair=%u eye=%u same=%u object=%p queued=%.5f,%.5f,%.5f drawn=%.5f,%.5f,%.5f forward=%.5f,%.5f,%.5f\n",
            static_cast<unsigned long>(now),stereo.pair,stereo.eye,unsigned(stereo.sameSimulation),reinterpret_cast<void*>(object),
            queued.position[0],queued.position[1],queued.position[2],actual.position[0],actual.position[1],actual.position[2],
            actual.basis[0],actual.basis[1],actual.basis[2]);
}
inline bool ApplyWeapon(const State& s,std::uintptr_t entry,std::uintptr_t context,unsigned index){
    const bool mechanism=s.active&&s.mechanismTransform&&index<31&&(s.mechanismMask&(1u<<index));
    const unsigned part=s.active&&s.slide&&index==s.slide?0:s.active&&s.longSlide&&index==s.longSlide?1:2;
    const float* delta=part<2?s.delta[part]:index<31&&(s.magazineMask&(1u<<index))?s.magazineShift:nullptr;
    if(!mechanism){
        if(!delta)return false;
        float magnitude=0;
        for(unsigned a=0;a<3;++a){
            const auto v=delta[a];
            if(!std::isfinite(v)||std::fabs(v)>30)return false;
            magnitude+=v*v;
        }
        if(magnitude<.000001f)return false;
    }
    WeaponParts::Bone root{},output{};
    if(!Read(entry+0x48,root)||!Read(context+0x2C,output))return false;
    for(float v:root.basis)if(!std::isfinite(v)||std::fabs(v)>1.01f)return false;
    for(float v:output.position)if(!std::isfinite(v)||std::fabs(v)>1e6f)return false;
    if(mechanism){
        if(!WeaponParts::Finite(s.mechanismClosed)||!WeaponParts::Finite(s.mechanismPose))return false;
        if(s.mechanismBindPose)output=root; // Rigid vertices already contain their authored closed placement.
        WeaponParts::Bone closed{},pose{};
        for(unsigned row=0;row<3;++row){WeaponParts::Vector(s.mechanismClosed.basis+row*3,root.basis,closed.basis+row*3);WeaponParts::Vector(s.mechanismPose.basis+row*3,root.basis,pose.basis+row*3);}
        WeaponParts::Vector(s.mechanismClosed.position,root.basis,closed.position);WeaponParts::Vector(s.mechanismPose.position,root.basis,pose.position);
        for(unsigned a=0;a<3;++a){closed.position[a]+=root.position[a];pose.position[a]+=root.position[a];}
        Rebase(output,closed,pose);
        if(!WriteMatrix(context,output))return false;
    }else{
        float shift[3]{};WeaponParts::Vector(delta,root.basis,shift);
        for(unsigned a=0;a<3;++a)output.position[a]+=shift[a];SIZE_T n=0;
        if(!WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(context+0x50),output.position,12,&n)||n!=12)return false;
    }
    ++slideDraws;return true;
}
inline void DrawInterior(const State& s,std::uintptr_t e,std::uintptr_t c){
    std::uintptr_t wrapper=0,device=0;
    if(!Read(GameAddress::At(executable,0x50AF0C),wrapper)||!Read(wrapper+4,device)||!device)return;
    WeaponParts::Bone root{},view{};D3DMATRIX projection{};
    if(!Read(e+0x48,root)||!Read(c+0x5C,view)||!Read(c+0x198,projection)||std::fabs(projection._34)<.5f)return;
    auto* d3d=reinterpret_cast<IDirect3DDevice9*>(device);IDirect3DSurface9* depth=nullptr;
    if(FAILED(d3d->GetDepthStencilSurface(&depth))||!depth)return;depth->Release();
    auto liner=s.interior;
    if(liner.followsSlide)for(unsigned a=0;a<3;++a)liner.center[a]+=s.delta[0][a];
    float scale=1;if(!Read(c+0x184,scale)||!std::isfinite(scale)||scale<.05f||scale>4)scale=1;
    if(NativeInterior::Draw(d3d,liner,root,view,projection,scale)==S_OK)++interiorDraws;
}
inline bool Apply(std::uintptr_t entry,std::uintptr_t context,std::uintptr_t instance,bool drawInterior=false,bool staticGeometry=false){
    const auto tick=staticGeometry?0u:renderTick.load(std::memory_order_relaxed);
    const auto scene=sceneTick.load(std::memory_order_relaxed),props=propTick.load(std::memory_order_relaxed);
    const auto rounds=roundTick.load(std::memory_order_relaxed);
    if(!tick&&!scene&&!props&&!rounds)return false;
    const auto now=GetTickCount();
    const bool freshRounds=rounds&&now-rounds<=150;
    if((!tick||now-tick>150)&&(!scene||now-scene>150)&&(!props||now-props>150)&&!freshRounds)return false;
    std::uintptr_t base=0,geom=0;
    if(!Read(entry+0x8C,base)||!base)return false;
    if(staticGeometry&&base!=sceneLocators[0].load(std::memory_order_relaxed)&&
       base!=sceneLocators[1].load(std::memory_order_relaxed)&&base!=propLocators[0].load(std::memory_order_relaxed)&&
       base!=propLocators[1].load(std::memory_order_relaxed)&&
       (!freshRounds||std::none_of(std::begin(roundLocators),std::end(roundLocators),
           [base](const auto& locator){return locator.load(std::memory_order_relaxed)==base;})))return false;
    if(!Read(base+0x60,geom)||!geom||!TryAcquireSRWLockShared(&lock))return false;
    const bool fresh=!staticGeometry&&now-state.tick<=150;
    const bool scenePickup=scene&&now-scene<=150&&(geom==carriedScene||geom==carriedSceneMesh);
    const bool sceneProp=props&&now-props<=150&&(geom==carriedProps[0]||geom==carriedProps[1]);
    const bool trackedMagazine=fresh&&(geom==state.heldMagazine||geom==state.seatingMagazine);
    const bool trackedRound=freshRounds&&std::find(std::begin(carriedRounds),std::end(carriedRounds),geom)!=std::end(carriedRounds);
    if(scenePickup||sceneProp||trackedRound){
        ReleaseSRWLockShared(&lock);
        // Both static and rigid entries may be queued before the wrist or
        // receiver is finalized. Apply the current root to that exact mesh.
        const bool rebased=ApplyMagazinePose(entry,context,base,geom);
        if(rebased)TraceSceneDraw(geom,entry,context,now);
        return rebased;
    }
    bool magazine=trackedMagazine;
    if(fresh&&!magazine)
        for(auto part:state.magazines)if(part==geom){magazine=true;break;}
    if(magazine){
        ReleaseSRWLockShared(&lock);
        ++magazineDraws;
        return !trackedMagazine||ApplyMagazinePose(entry,context,base,geom);
    }
    if(!fresh||geom!=state.ground||!WeaponWork(state)){
        ReleaseSRWLockShared(&lock);
        return false;
    }
    const auto s=state;
    ReleaseSRWLockShared(&lock);
    std::uintptr_t renderObject=0,primitive=0;std::uint32_t handle=0,index=0;
    if(!Read(instance+4,renderObject)||!Read(renderObject+8,handle)||!Primitive(handle,primitive)||!Read(primitive+0x3C,index))return false;
    const bool changed=ApplyWeapon(s,entry,context,index);
    if(drawInterior&&s.active&&s.interior.visible&&index==s.frame)DrawInterior(s,entry,context);
    return changed;
}
inline void __fastcall Hook(void* entry,void*,void* context,const void* instance){
    original(entry,context,instance);
    Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(context),
          reinterpret_cast<std::uintptr_t>(instance),true);
}
inline void __cdecl DrawStaticGeometry(void* entry,void* context){
    Apply(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(context),0,false,true);
}
inline bool ConnectStaticGeometry(){
    const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto connect=camera?reinterpret_cast<WorldBillboardNative::RegisterDraw>(
        GetProcAddress(camera,"BloodMoneyCamera_RegisterStaticGeometryDraw")):nullptr;
    return connect&&connect(WorldBillboardNative::DrawVersion,DrawStaticGeometry);
}
inline bool Install(std::uintptr_t base){
    if(installed)return executable==base;
    // ZRenderEntryBonesRigid::SetRenderContext; shared by rigid D3D entries.
    const unsigned char prefix[]{0x8B,0x44,0x24,8,0x81,0xEC,0xB8,0,0,0,0x53,0x8B,0xD9,0x8B,0x48,4};
    auto* target=reinterpret_cast<void*>(GameAddress::At(base,0x785A0));
    if(!GameSignature::MatchPointer(target,prefix,sizeof(prefix)))return false;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&Hook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    executable=base;installed=true;return true;
}
}
