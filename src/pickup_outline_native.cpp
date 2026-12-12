#include "camera_anchor.hpp"
#include "../hands/src/hands_math.hpp"
#include "game_address.hpp"
#include "game_signature.hpp"
#include "pickup_outline_native.hpp"
#include "pickup_outline.hpp"
#include <windows.h>
#include <array>
#include <cstring>
#include "MinHook.h"
namespace PickupOutlineNative {
namespace {
using Draw=void(__thiscall*)(void*,void*,unsigned,void*,unsigned);
Draw originals[2]{};
using DrawBatch=void(__thiscall*)(void*,void*,void* const*,unsigned,void*);
DrawBatch originalBatch=nullptr;
using UnlockIndices=void(__thiscall*)(void*);
UnlockIndices originalUnlock=nullptr;

PackPose ReadPackPose(std::uintptr_t object,std::uintptr_t locator,std::uintptr_t instance){
    const auto read=[](std::uintptr_t at,auto& value){
        SIZE_T got=0;
        return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),
            &value,sizeof(value),&got)&&got==sizeof(value);
    };
    std::uintptr_t entry=0,owner=0;
    PackPose pose{};
    if(!read(instance+0x0C,entry)||!entry||!read(entry+0x8C,owner)||owner!=locator||
       !read(entry+0x48,pose.queued)||
       !ReadActorWorldRoot(object,read,pose.current,pose.current+9,false)||
       !HandsMath::Detail::Orthonormal(pose.queued,false)||!HandsMath::Detail::Orthonormal(pose.current,false)||
       !HandsMath::Detail::Finite(pose.queued+9,3))return {};
    for(unsigned i=0;i<12;++i)pose.changed=pose.changed||std::fabs(pose.queued[i]-pose.current[i])>.0001f;
    return pose;
}
struct PackIndexCapture;
thread_local PackIndexCapture* indexCapture=nullptr;
struct PackIndexCapture {
    PackIndexCapture* previous=indexCapture;
    PackIndices previousIndices=packIndices;
    std::array<std::uint32_t,4096> indices;
    unsigned count=0;
    const PackPose pose;

    PackIndexCapture(std::uintptr_t instance,std::uintptr_t pack,std::uintptr_t locator)
        :pose(ReadPackPose(pack,locator,instance)){
        // The native batch appends this many indices from the instance mesh.
        const auto mesh=*reinterpret_cast<const std::uintptr_t*>(instance+4);
        if(mesh)count=*reinterpret_cast<const unsigned*>(mesh+0x10);
        indexCapture=this;
        packIndices={};
    }
    ~PackIndexCapture(){indexCapture=previous;packIndices=previousIndices;}
};
void __fastcall UnlockBatchIndices(void* buffer,void*){
    if(const auto capture=indexCapture;capture&&capture->count&&capture->count<=capture->indices.size()){
        // Copy the submitted index range before native Unlock. Subsequent
        // batches can discard the underlying ring before the hands pass.
        const auto at=reinterpret_cast<std::uintptr_t>(buffer);
        const auto data=*reinterpret_cast<const void* const*>(at+4);
        const auto bytes=*reinterpret_cast<const unsigned*>(at+0x0C);
        const auto capacity=*reinterpret_cast<const unsigned*>(at+8);
        const auto end=bytes/sizeof(std::uint32_t);
        if(data&&bytes<=capacity&&end>=capture->count){
            std::memcpy(capture->indices.data(),data,capture->count*sizeof(std::uint32_t));
            packIndices={*reinterpret_cast<const void* const*>(at),capture->indices.data(),
                static_cast<unsigned>(end-capture->count),capture->count,capture->pose};
        }
    }
    originalUnlock(buffer);
}
std::atomic<ReadHeldPack> readHeldPack{nullptr};
std::atomic<ReadCacheKey> readCacheKey{nullptr};
thread_local SnapshotCache snapshotCache;
template<class T> bool ReadNative(std::uintptr_t address,T& result){
    SIZE_T bytes=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&result,sizeof(result),&bytes)&&
        bytes==sizeof(result);
}
const PickupOutlineBridge::Frame* Selection(){
    const auto read=PickupOutline::reader.load();
    if(!read){snapshotCache.Clear();return nullptr;}
    const auto key=readCacheKey.load();
    if(key)return snapshotCache.Get(key(),read,GetTickCount);
    static thread_local PickupOutlineBridge::Frame direct;
    direct={};
    return read(direct)&&direct.enabled&&(direct.color>>24)?&direct:nullptr;
}
std::uint32_t MatchSource(void* instance,const PickupOutlineBridge::Frame* frame){
    if(!frame)return 0;
    const std::uint32_t targets[]{frame->items[0].object,frame->items[1].object};
    if(!targets[0]&&!targets[1])return 0;
    return PickupOutlineNative::Match(reinterpret_cast<std::uintptr_t>(instance),targets,
        [](std::uintptr_t address,auto& value){return ReadNative(address,value);});
}
template<class Draw> void WithDrawSource(void* instance,Draw draw){
    const auto* frame=Selection();
    const auto source=MatchSource(instance,frame);
    const auto address=reinterpret_cast<std::uintptr_t>(instance);
    if(source){
        const auto selected=*frame;
        Scope scope(source,address,&selected);
        draw();
        return;
    }
    Scope scope(0,address);
    draw();
}
void __fastcall List(void* instance,void*,void* ranges,unsigned vertices,void* context,unsigned mode){
    WithDrawSource(instance,[&]{originals[0](instance,ranges,vertices,context,mode);});
}
void __fastcall Strip(void* instance,void*,void* ranges,unsigned vertices,void* context,unsigned mode){
    WithDrawSource(instance,[&]{originals[1](instance,ranges,vertices,context,mode);});
}
struct BatchTarget {std::uintptr_t locator=0;std::uint32_t object=0;};
BatchTarget BatchItem(const PickupOutlineBridge::Item& item){
    std::uintptr_t locator=0,owner=0;
    if(item.ref&&item.object&&ReadNative(item.object+4,locator)&&locator&&
       ReadNative(locator+0x60,owner)&&owner==item.object)return {locator,item.object};
    return {};
}
template<unsigned Count>
std::uint32_t BatchSource(std::uintptr_t locator,const BatchTarget (&targets)[Count]){
    if constexpr(Count==1){if(!targets[0].object)return 0;}
    else if(!targets[0].object&&!targets[1].object)return 0;
    // The native batch owns these instance locators for the entire draw.
    // Walk their parent links without crossing the process boundary per mesh.
    for(unsigned level=0;locator&&level<16;++level){
        for(const auto& target:targets)if(target.locator==locator)return target.object;
        const auto parent=*reinterpret_cast<const std::uintptr_t*>(locator+0x50);
        if(parent==locator)break;
        locator=parent;
    }
    return 0;
}
void __fastcall Batch(void* material,void*,void* pass,void* const* instances,unsigned count,void* context){
    if(!instances||!count||count>8192){originalBatch(material,pass,instances,count,context);return;}
    const auto* frame=Selection();
    const auto held=readHeldPack.load();
    const auto pack=held?held():0u;
    std::uintptr_t packLocator=0,owner=0;
    if(pack&&(!ReadNative(pack+4,packLocator)||!packLocator||!ReadNative(packLocator+0x60,owner)||owner!=pack))packLocator=0;
    if(!frame&&!packLocator){originalBatch(material,pass,instances,count,context);return;}
    const BatchTarget heldTarget[]{{packLocator,packLocator?pack:0u}};

    const PickupOutlineBridge::Frame selected=frame?*frame:PickupOutlineBridge::Frame{};
    const BatchTarget targets[]{BatchItem(selected.items[0]),BatchItem(selected.items[1])};
    unsigned first=0;
    for(unsigned i=0;i<count;++i){
        const auto instance=reinterpret_cast<std::uintptr_t>(instances[i]);
        if(!instance)continue;
        const auto locator=*reinterpret_cast<const std::uintptr_t*>(instance+8);
        const auto source=BatchSource(locator,targets);
        // Rebase the rendered mesh's own local transform. A mission pickup
        // may have its primitive at the root or under several child locators.
        const auto heldMesh=packLocator&&BatchSource(locator,heldTarget)?
            PickupOutlineNative::Source(instance,ReadNative<std::uint32_t>):0u;
        if(!source&&!heldMesh)continue;
        if(i>first)originalBatch(material,pass,instances+first,i-first,context);
        {
            Scope exact(source,instance,source?&selected:nullptr);
            if(heldMesh){
                PackIndexCapture capture(instance,heldMesh,locator);
                originalBatch(material,pass,instances+i,1,context);
            }else originalBatch(material,pass,instances+i,1,context);
        }
        first=i+1;
    }
    if(first<count)originalBatch(material,pass,instances+first,count-first,context);
}

void InstallBatches(std::uintptr_t base,ReadHeldPack read){
    auto* batch=reinterpret_cast<void*>(GameAddress::At(base,0x9E1A0));
    constexpr unsigned char batchPrefix[]{0x55,0x8b,0xec,0x83,0xec,0x68,0x53,0x56,0x57,0x8b,0xd9};
    if(!GameSignature::MatchPointer(batch,batchPrefix,sizeof(batchPrefix))||
       MH_CreateHook(batch,reinterpret_cast<void*>(&Batch),reinterpret_cast<void**>(&originalBatch))!=MH_OK)return;
    if(MH_EnableHook(batch)!=MH_OK){
        MH_RemoveHook(batch);
        return;
    }
    auto* unlock=reinterpret_cast<void*>(GameAddress::At(base,0x900B0));
    constexpr unsigned char unlockPrefix[]{0x56,0x8b,0xf1,0x8b,0x46,0x04,0x85,0xc0,0x75,0x01,0xcc,0x8b,0x06};
    if(!read||!GameSignature::MatchPointer(unlock,unlockPrefix,sizeof(unlockPrefix))||
       MH_CreateHook(unlock,reinterpret_cast<void*>(&UnlockBatchIndices),reinterpret_cast<void**>(&originalUnlock))!=MH_OK)return;
    if(MH_EnableHook(unlock)==MH_OK)readHeldPack=read;
    else MH_RemoveHook(unlock);
}

}
bool Install(ReadCacheKey read,ReadHeldPack heldPack){
    const auto base=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    void* targets[]{reinterpret_cast<void*>(GameAddress::At(base,0x90c30)),reinterpret_cast<void*>(GameAddress::At(base,0x90be0))};
    const unsigned char signature[]{0x53,0x8b,0x1d,0x0c,0xaf,0x90,0x00,0x56,0x57};
    for(auto target:targets)if(!GameSignature::MatchPointer(target,signature,sizeof(signature)))return false;
    void* detours[]{reinterpret_cast<void*>(&List),reinterpret_cast<void*>(&Strip)};
    unsigned created=0;
    for(;created<2;++created)if(MH_CreateHook(targets[created],detours[created],reinterpret_cast<void**>(&originals[created]))!=MH_OK)break;
    bool okay=created==2;
    if(okay)for(auto target:targets)if(MH_EnableHook(target)!=MH_OK){okay=false;break;}
    if(!okay)for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
    if(okay){
        readCacheKey=read;
        InstallBatches(base,heldPack);
    }
    return okay;
}
}
