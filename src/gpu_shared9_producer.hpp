#pragma once
#include "gpu_shared9_ipc.hpp"
#include "cpu_timer.hpp"
#include <d3d9.h>
#include <algorithm>

namespace SharedD3D9 {
// DXVK 3.1.1 public ID3D9VkInteropDevice interface. Only GetVulkanHandles
// is needed to read the Vulkan adapter LUID. Rendering stays on the D3D9 API.
struct VulkanInteropDevice : IUnknown {
    virtual void STDMETHODCALLTYPE GetVulkanHandles(void** instance,void** physicalDevice,void** device)=0;
};
inline HRESULT DXVKAdapter(IDirect3DDevice9* device,LUID& adapter) {
    constexpr GUID interop={0x2eaa4b89,0x0107,0x4bdb,{0x87,0xf7,0x0f,0x54,0x1c,0x49,0x3c,0xe0}};
    GPUFrame::Object<VulkanInteropDevice> bridge;
    const auto hr=device->QueryInterface(interop,reinterpret_cast<void**>(bridge.Put()));
    if(FAILED(hr)||!bridge.p)return FAILED(hr)?hr:E_NOINTERFACE;
    void *instance=nullptr,*physical=nullptr,*logical=nullptr;
    bridge->GetVulkanHandles(&instance,&physical,&logical);
    if(!instance||!physical||!logical)return E_NOINTERFACE;

    using VulkanProc=void(WINAPI*)();
    using GetProc=VulkanProc(WINAPI*)(void*,const char*);
    using Properties=void(WINAPI*)(void*,void*);
    const auto loader=GetModuleHandleW(L"vulkan-1.dll");
    const auto get=loader?reinterpret_cast<GetProc>(GetProcAddress(loader,"vkGetInstanceProcAddr")):nullptr;
    const auto props=get?reinterpret_cast<Properties>(get(instance,"vkGetPhysicalDeviceProperties2")):nullptr;
    if(!props)return E_NOINTERFACE;

    struct DeviceIDProperties {
        std::uint32_t type=1000071004; // VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES
        void* next=nullptr;
        std::uint8_t device[16]{},driver[16]{},luid[8]{};
        std::uint32_t node=0,valid=0;
    } id;
    // Vulkan 1.x has a fixed VkPhysicalDeviceProperties ABI. The mandatory
    // parent payload is deliberately overallocated and never interpreted.
    constexpr std::uint64_t sentinel=0x18273645abcdef02ull;
    struct alignas(8) Properties2 {
        std::uint32_t type=1000059001; // VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2
        void* next=nullptr;
        alignas(8) std::uint8_t unused[2048]{};
        std::uint64_t check=sentinel;
    } block;
    static_assert(offsetof(Properties2,unused)==(sizeof(void*)==4?8:16),"Vulkan properties2 ABI");
    static_assert(sizeof(DeviceIDProperties)==(sizeof(void*)==4?56:64)&&sizeof(LUID)==8,"Vulkan ID properties ABI");
    block.next=&id;
    props(physical,&block);
    if(block.check!=sentinel||!id.valid)return E_NOINTERFACE;
    std::memcpy(&adapter,id.luid,sizeof(adapter));
    return S_OK;
}

struct Producer {
    static constexpr DWORD StallRetryDelayMs=500;
    static constexpr DWORD MaxStallRetryDelayMs=4000;
    static constexpr DWORD StallHistoryMs=12000;
    static constexpr DWORD StallThreshold(bool pairedScene) {return pairedScene?500:2000;}
    struct SlotClaim {
        unsigned index=Slots;
        LONG previous=Free;
    };
    struct Generation {
        unsigned id=0;
        GPUFrame::Object<IDirect3DTexture9> texture[Slots];
        GPUFrame::Object<IDirect3DSurface9> surface[Slots];
        GPUFrame::Object<IDirect3DQuery9> event[Slots];
        bool pending[Slots]{};
        unsigned completionSlot[Slots]{};
    };

    std::shared_ptr<Section> section;
    std::unique_ptr<Generation> active;
    std::uint64_t copies=0,ready=0,busy=0,failures=0,eventQueries=0;
    std::uint64_t busyLeft=0,busyRight=0,busyProducerPending=0,busyConsumerPending=0,busyProtectedUnread=0,borrowed=0;
    std::uint64_t restoredReady=0;
    HRESULT result=S_OK;
    const char* reason="shared9_disabled";

    bool Open() {
        if(section)return true;
        section=OpenSection(GetCurrentProcessId(),Born(GetCurrentProcess()),true);
        reason=section?"shared9_waiting_for_source":"shared9_mapping_unavailable";
        return bool(section);
    }
    std::uint64_t Revision()const {return revision;}
    void SetProtectedSlots(unsigned mask) {protectedSlots=mask;}
    void CancelPair() {
        if(active&&reservedRight.index<Slots)RestoreClaim(reservedRight);
        reservedRight={};
        if(active&&awaitingPair<Slots){
            const auto left=awaitingPair;
            awaitingPair=Slots;
            const auto hr=SignalCompletion(left);
            if(FAILED(hr))FailGeneration(hr,"shared9_event_failed");
            else active->completionSlot[left]=left;
        }
    }
    bool MatchesSource(IDirect3DDevice9* device,unsigned w,unsigned h)const {
        return active&&!lost&&source==device&&width==w&&height==h;
    }
    void RejectStalledPublication() {
        if(active)SuspendForStall("shared9_publication_stalled_cpu_fallback");
    }

    // Presentation thread only. DEFAULT-pool imports must leave before Reset.
    void Invalidate() {
        ReleaseImports();
        if(section)Describe(0,0);
        source=nullptr;
        supported=false;
        lost=false;
        rejectedOffer=0;
        reason="shared9_source_reset";
    }

    void Poll() {
        if(!active)return;
        auto& shared=*section->shared;
        if(!Host()){
            ReleaseImports();
            reason="shared9_waiting_for_host";
            return;
        }
        if(!active)return; // Host changed owners and retired the old imports.
        for(unsigned i=0;i<Slots;++i){
            if(!active->pending[i]||active->completionSlot[i]!=i)continue;
            const auto hr=active->event[i]->GetData(nullptr,0,0);
            if(hr==S_FALSE)continue;
            if(FAILED(hr)){
                FailGeneration(hr,"shared9_event_failed");
                return;
            }
            const auto finished=FrameMetrics::Counter();
            for(unsigned slotIndex=0;slotIndex<Slots;++slotIndex){
                if(!active->pending[slotIndex]||active->completionSlot[slotIndex]!=i)continue;
                active->pending[slotIndex]=false;
                auto& slot=shared.slots[slotIndex];
                slot.readyCounter=finished;
                if(Change(slot,active->id,Writing,SharedD3D9::Ready))++ready;
            }
        }
    }

    bool Ready(unsigned slot,std::uint64_t frameId,unsigned epoch)const {
        if(!active||slot>=Slots||active->pending[slot])return false;
        const auto& shared=*section->shared;
        const auto& entry=shared.slots[slot];
        const auto heartbeat=DWORD(Load(shared.offer.tick));
        return DWORD(Load(shared.offer.pid))==host&&Load(shared.offer.enabled)&&
            DWORD(GetTickCount()-heartbeat)<=1000&&
            unsigned(Load(shared.offer.failedRequest))!=request&&
            Load(entry.state)==SharedD3D9::Ready&&entry.generation==active->id&&
            entry.epoch==epoch&&entry.metadata.frameId==frameId;
    }

    // -1 uses CPU capture, 0 applies backpressure, 1 accepts a GPU write. A
    // queued slot is visible to the host only after Poll confirms its event.
    int Try(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned mask,
            const VRIPC::EyeMetadata& metadata,unsigned epoch,unsigned& selected,bool sameFrame=false) {
        if(!section||!device||!back||mask<1||mask>3||!ValidSize(metadata.width,metadata.height))return -1;
        auto& shared=*section->shared;
        if(source!=device){
            Invalidate();
            source=device;
            result=DXVKAdapter(device,adapter);
            supported=SUCCEEDED(result);
        }
        if(!supported){reason="shared9_not_dxvk_or_luid_unavailable";return -1;}
        if(lost)return 0;
        D3DSURFACE_DESC desc{};
        if(FAILED(back->GetDesc(&desc))||desc.Format!=D3DFMT_A8R8G8B8||
           desc.Width!=metadata.width||desc.Height!=metadata.height){
            reason="shared9_source_requires_cpu_compatibility_path";
            return -1;
        }
        if(width!=metadata.width||height!=metadata.height){
            ReleaseImports();
            Describe(metadata.width,metadata.height);
        }
        InterlockedExchange(&shared.source.tick,LONG(GetTickCount()));
        if(!Host()){
            if(active)ReleaseImports();
            reason="shared9_waiting_for_host";
            return -1;
        }
        if(unsigned(Load(shared.offer.failedRequest))==request){
            if(active)ReleaseImports();
            reason="shared9_host_rejected_request";
            return -1;
        }
        Description offer;
        if(!ReadOffer(shared,offer)||offer.request!=request||!offer.generation){
            reason="shared9_waiting_for_textures";
            return -1;
        }
        if(offer.width!=width||offer.height!=height||offer.format!=87||!SameAdapter(offer.adapter,adapter)){
            reason="shared9_offer_mismatch";
            return -1;
        }
        if(offer.generation==rejectedOffer)return -1;
        if((!active||active->id!=offer.generation)&&!Import(device,offer))return -1;
        if(suspendedForStall&&DWORD(GetTickCount()-suspendedAt)<stallRetryDelay)return -1;

        const unsigned side=mask==2?1:0;
        const bool pairedScene=sameFrame&&mask!=3&&metadata.poseValid==VRIPC::kSceneFrame;
        unsigned slot=Slots;
        if(pairedScene&&side){
            if(reservedRight.index==Slots||reservedEpoch!=epoch||reservedFrame!=metadata.frameId){
                CancelPair();
                // The left eye used a different transport or this generation
                // was retired. The CPU path can still finish its own pair.
                return -1;
            }
            slot=reservedRight.index;
            reservedRight={};
        }else{
            CancelPair();
            if(!active)return -1;
            const auto claim=Claim(side);
            slot=claim.index;
            if(pairedScene&&slot<Slots){
                // Reserve both slots before submitting any copy. Otherwise
                // the right pass can recycle its already-ready left image.
                reservedRight=Claim(1);
                if(reservedRight.index==Slots){
                    RestoreClaim(claim);
                    slot=Slots;
                }else{
                    reservedEpoch=epoch;
                    reservedFrame=metadata.frameId+1;
                }
            }
        }
        if(slot==Slots){
            if(suspendedForStall)return -1;
            RecordBusy(side);
            reason="shared9_ring_busy";
            if(!RingStalled(side,GetTickCount(),StallThreshold(pairedScene)))return 0;
            SuspendForStall("shared9_stalled_ring_cpu_fallback");
            return -1;
        }
        busyPending[side]=false;
        const auto queued=FrameMetrics::Counter();
        result=device->StretchRect(back,nullptr,active->surface[slot].p,nullptr,D3DTEXF_NONE);
        const bool deferFence=pairedScene&&!side;
        if(SUCCEEDED(result)&&!deferFence)result=SignalCompletion(slot);
        if(FAILED(result)){
            // A resolve may already be queued when Issue fails. Keep the
            // slot Writing and reject this generation rather than reuse it.
            FailGeneration(result,"shared9_copy_failed");
            return lost?0:-1;
        }
        auto& token=shared.slots[slot];
        if(token.generation!=active->id){
            ReleaseImports();
            reason="shared9_offer_replaced";
            return -1;
        }
        token.serial=++serial;
        token.epoch=epoch;
        token.mask=mask;
        token.metadata=metadata;
        token.queuedCounter=queued;
        token.readyCounter=0;
        MemoryBarrier();
        active->pending[slot]=true;
        active->completionSlot[slot]=deferFence?Slots:slot;
        // An event after the right copy signals completion of both writes on
        // the same D3D9 queue. CancelPair fences a left copy if replay aborts.
        if(deferFence)awaitingPair=slot;
        else if(pairedScene&&awaitingPair<Slots){
            active->completionSlot[awaitingPair]=slot;
            awaitingPair=Slots;
        }
        const unsigned ring=slot/PerEye;
        nextSlot[ring]=(slot%PerEye+1)%PerEye;
        if(ring!=side)++borrowed;
        selected=slot;
        ++copies;
        suspendedForStall=false;
        reason="shared9_gpu_queued";
        return 1;
    }

private:
    DWORD host=0;
    std::uint64_t hostCreation=0,serial=0,revision=0;
    unsigned request=0,width=0,height=0,rejectedOffer=0,protectedSlots=0,nextSlot[2]{};
    SlotClaim reservedRight;
    unsigned reservedEpoch=0,awaitingPair=Slots;
    std::uint64_t reservedFrame=0;
    IDirect3DDevice9* source=nullptr;
    LUID adapter{};
    bool supported=false,lost=false,busyPending[2]{};
    DWORD busySince[2]{},lastBusyTick[2]{};
    bool suspendedForStall=false;
    DWORD suspendedAt=0,stallRetryDelay=StallRetryDelayMs;

    HRESULT SignalCompletion(unsigned slot) {
        const auto hr=active->event[slot]->Issue(D3DISSUE_END);
        if(SUCCEEDED(hr))++eventQueries;
        return hr;
    }
    void ReleaseImports() {
        ++revision;
        reservedRight={};
        awaitingPair=Slots;
        active.reset();
        protectedSlots=0;
        busyPending[0]=busyPending[1]=false;
        suspendedForStall=false;
        suspendedAt=0;stallRetryDelay=StallRetryDelayMs;
        if(section)InterlockedExchange(&section->shared->source.accepted,0);
    }
    void Describe(unsigned w,unsigned h) {
        auto& dst=section->shared->source;
        if(!++request)++request;
        InterlockedIncrement(&dst.sequence);
        dst.request=request;
        dst.width=w;
        dst.height=h;
        dst.adapter=adapter;
        MemoryBarrier();
        InterlockedIncrement(&dst.sequence);
        width=w;
        height=h;
    }
    bool Host() {
        auto& offer=section->shared->offer;
        const DWORD pid=DWORD(Load(offer.pid));
        if(!pid||!Load(offer.enabled))return false;
        const auto heartbeat=DWORD(Load(offer.tick));
        if(DWORD(GetTickCount()-heartbeat)>1000)return false;
        const auto created=offer.creation;
        if(pid==host&&created==hostCreation)return true;
        GPUFrame::Handle process;
        process.p=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(!process.p||!created||Born(process.p)!=created||WaitForSingleObject(process.p,0)!=WAIT_TIMEOUT)return false;
        if(active)ReleaseImports();
        host=pid;
        hostCreation=created;
        rejectedOffer=0;
        return true;
    }
    bool Import(IDirect3DDevice9* device,const Description& offer) {
        ReleaseImports();
        std::unique_ptr<Generation> next;
        try {next=std::make_unique<Generation>();}
        catch(...){Reject(offer.generation,E_OUTOFMEMORY,"shared9_import_failed");return false;}
        next->id=offer.generation;
        result=S_OK;
        for(unsigned i=0;i<Slots&&SUCCEEDED(result);++i){
            if(!offer.handles[i]||offer.handles[i]>=UINT32_MAX){result=E_INVALIDARG;break;}
            auto handle=reinterpret_cast<HANDLE>(std::uintptr_t(offer.handles[i]));
            result=device->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,
                D3DPOOL_DEFAULT,next->texture[i].Put(),&handle);
            if(SUCCEEDED(result))result=next->texture[i]->GetSurfaceLevel(0,next->surface[i].Put());
            if(SUCCEEDED(result))result=device->CreateQuery(D3DQUERYTYPE_EVENT,next->event[i].Put());
        }
        if(FAILED(result)){Reject(offer.generation,result,"shared9_import_failed");return false;}
        auto& shared=*section->shared;
        Description checked;
        if(!ReadOffer(shared,checked)||checked.generation!=offer.generation||checked.request!=request){
            reason="shared9_offer_replaced";
            return false;
        }
        active=std::move(next);
        InterlockedExchange(&shared.source.accepted,LONG(active->id));
        return true;
    }
    unsigned ClaimFree(unsigned ring,bool protectedSlot) {
        auto& shared=*section->shared;
        for(unsigned n=0;n<PerEye;++n){
            const unsigned slot=ring*PerEye+(nextSlot[ring]+n)%PerEye;
            if(bool(protectedSlots&(1u<<slot))!=protectedSlot||active->pending[slot])continue;
            if(Change(shared.slots[slot],active->id,Free,Writing))return slot;
        }
        return Slots;
    }
    unsigned ClaimOldestReady() {
        auto& shared=*section->shared;
        unsigned excluded=protectedSlots;
        for(unsigned attempt=0;attempt<Slots;++attempt){
            std::uint64_t oldest=UINT64_MAX;
            unsigned chosen=Slots;
            for(unsigned i=0;i<Slots;++i){
                const auto& slot=shared.slots[i];
                if((excluded&(1u<<i))||active->pending[i]||Load(slot.state)!=SharedD3D9::Ready||slot.generation!=active->id)continue;
                if(slot.metadata.frameId<oldest){oldest=slot.metadata.frameId;chosen=i;}
            }
            if(chosen==Slots)return Slots;
            if(Change(shared.slots[chosen],active->id,SharedD3D9::Ready,Writing))return chosen;
            excluded|=1u<<chosen;
        }
        return Slots;
    }
    SlotClaim Claim(unsigned side) {
        auto slot=ClaimFree(side,false);
        if(slot==Slots)slot=ClaimFree(1-side,false);
        // The host progresses a published slot to Free after its GPU read
        // completes and retains its own copy. Reuse these before dropping an
        // unannounced image that may still be waiting for its opposite eye.
        if(slot==Slots)slot=ClaimFree(side,true);
        if(slot==Slots)slot=ClaimFree(1-side,true);
        if(slot<Slots)return {slot,Free};
        return {ClaimOldestReady(),SharedD3D9::Ready};
    }
    void RestoreClaim(SlotClaim claim) {
        // No copy was queued, so an evicted ready image still has its pixels
        // and metadata. Keep it available for its original opposite eye.
        if(Change(section->shared->slots[claim.index],active->id,Writing,claim.previous)&&
           claim.previous==SharedD3D9::Ready)++restoredReady;
    }
    void RecordBusy(unsigned side) {
        ++busy;
        ++(side?busyRight:busyLeft);
        bool producerPending=false,consumerPending=false,protectedUnread=false;
        auto& shared=*section->shared;
        for(unsigned i=0;i<Slots;++i){
            const auto& slot=shared.slots[i];
            const LONG state=Load(slot.state);
            if(slot.generation!=active->id)continue;
            producerPending|=active->pending[i]||state==Writing;
            consumerPending|=state==Reading||state==ReadPending;
            protectedUnread|=(protectedSlots&(1u<<i))&&state==SharedD3D9::Ready;
        }
        // A full ring can contain slots blocked by different owners.
        if(producerPending)++busyProducerPending;
        if(consumerPending)++busyConsumerPending;
        if(protectedUnread)++busyProtectedUnread;
    }
    bool RingStalled(unsigned side,DWORD now,DWORD threshold) {
        if(!busyPending[side]||DWORD(now-lastBusyTick[side])>500){
            busyPending[side]=true;
            busySince[side]=now;
        }
        lastBusyTick[side]=now;
        return DWORD(now-busySince[side])>=threshold;
    }
    void Reject(unsigned offer,HRESULT hr,const char* why) {
        ++failures;
        rejectedOffer=offer;
        result=hr;
        reason=why;
        lost=hr==D3DERR_DEVICELOST||hr==D3DERR_DEVICENOTRESET;
    }
    void FailGeneration(HRESULT hr,const char* why) {
        Reject(active->id,hr,why);
        ReleaseImports();
    }
    void SuspendForStall(const char* why) {
        // Keep the imported slots and their GPU queries alive. During CPU
        // fallback the host can finish its outstanding reads; the next left
        // eye resumes only after the ring can be claimed again.
        ++failures;
        ++revision;
        CancelPair();
        if(!active)return;
        const auto now=GetTickCount();
        // Keep short recoverable stalls on the usual retry cadence. Repeated
        // stalls use a longer CPU interval instead of switching every second.
        stallRetryDelay=suspendedAt&&DWORD(now-suspendedAt)<StallHistoryMs?
            std::min(stallRetryDelay*2,MaxStallRetryDelayMs):StallRetryDelayMs;
        suspendedForStall=true;
        suspendedAt=now;
        busyPending[0]=busyPending[1]=false;
        result=HRESULT_FROM_WIN32(WAIT_TIMEOUT);
        reason=why;
    }
};
}
