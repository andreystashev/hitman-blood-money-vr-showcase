#include "vr_bridge.hpp"
#include "vr_math.hpp"
#include "frame_copy.hpp"
#include "gpu_frame_producer.hpp"
#include "gpu_shared9_producer.hpp"
#include "gpu_shared9_publication.hpp"
#include "gpu_buffer_profile.hpp"
#include "scene_pair.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <new>

namespace VRBridge {
namespace {
wchar_t hostPath[MAX_PATH]{};
wchar_t packageFolder[MAX_PATH]{};
VRBackend::Kind backend=VRBackend::Kind::Meta;
LogCallback logCallback=nullptr;
std::atomic<bool> requested{false},hostRunning{false};
std::atomic<LONG> bridgeError{0};
std::atomic<VRIPC::SharedFrames*> mapping{nullptr};
HANDLE mapHandle=nullptr,hostProcess=nullptr;
std::size_t committedPixels[2]{};
SRWLOCK publishLock=SRWLOCK_INIT;
bool closing=false;
DWORD lastOriginRestart=0;
bool retriedOrigin=false;
std::atomic<bool> gpuEnabled{false};
GPUFrame::Producer* gpu=nullptr; // Game lifetime; never release D3D under loader lock.
// Both GPU transports use kGPU on the wire but must have distinct epochs.
constexpr unsigned Shared9Transport=2;
unsigned transport=VRIPC::kCPU,transportEpoch=1;
std::atomic<bool> shared9Enabled{false};
SharedD3D9::Producer* shared9=nullptr;
SharedD3D9::Publications shared9Publications;
std::uint64_t shared9Revision=0,shared9Published=0;
std::uint64_t shared9PairLeft=0,shared9PairRight=0;
DWORD shared9WaitingSince=0,shared9LastQueue=0;
bool shared9AwaitingPublication=false;
struct GPUImage {
    VRIPC::EyeMetadata metadata{};
    unsigned slot=0,epoch=0,generation=0;
};
GPUImage pendingPair[2];
void ClearGPUScenePair(){pendingPair[0]=pendingPair[1]={};}
struct On12ScenePair { GPUImage eyes[2]; };
On12ScenePair queuedOn12Pairs[2]{};
unsigned on12PublishedSlots=0,on12PublishedGeneration=0;
void ClearQueuedOn12Pairs(){
    queuedOn12Pairs[0]=queuedOn12Pairs[1]={};
    on12PublishedSlots=on12PublishedGeneration=0;
}
struct CPULeftImage {
    std::unique_ptr<std::uint8_t[]> pixels;
    VRIPC::EyeMetadata metadata{};
    std::size_t capacity=0,refusedBytes=0;
    bool opaque=false,exposed=false;
    void Clear(){metadata={};exposed=false;}
    bool Stage(const VRIPC::EyeMetadata& image,const std::uint8_t* source,
               std::size_t bytes,unsigned stride,bool forceOpaque){
        if(bytes>capacity){
            if(refusedBytes==bytes)return false;
            std::unique_ptr<std::uint8_t[]> next(new(std::nothrow) std::uint8_t[bytes]);
            if(!next){refusedBytes=bytes;return false;}
            pixels=std::move(next);capacity=bytes;
        }
        FrameCopy::BGRA(pixels.get(),source,image.width,image.height,stride,false);
        metadata=image;opaque=forceOpaque;
        return true;
    }
} cpuLeft;
unsigned EpochFor(unsigned mode){
    const unsigned epoch=transportEpoch+(transport!=mode);
    return epoch?epoch:1;
}
void ClearShared9Publications(){
    if(!shared9)return;
    shared9->CancelPair();
    shared9Publications={};
    shared9PairLeft=shared9PairRight=0;
    shared9AwaitingPublication=false;
    shared9->SetProtectedSlots(0);
}
void SynchronizeShared9Revision(){
    if(shared9Revision==shared9->Revision())return;
    shared9Revision=shared9->Revision();
    ClearShared9Publications();
}
void SetTransport(unsigned mode) {
    if(mode==VRIPC::kCPU&&shared9AwaitingPublication)ClearShared9Publications();
    if(mode!=VRIPC::kGPU)ClearQueuedOn12Pairs();
    if(transport==mode)return;
    transportEpoch=EpochFor(mode);transport=mode;
    const unsigned wire=mode==VRIPC::kCPU?VRIPC::kCPU:VRIPC::kGPU;
    for(auto& eye:mapping.load()->eyes){
        InterlockedIncrement(&eye.sequence);eye.transport=wire;eye.transportEpoch=transportEpoch;
        MemoryBarrier();InterlockedExchange(&eye.sequence,0);
    }
}
void PublishGPUImages(unsigned mask,const GPUImage (&images)[2],unsigned mode=VRIPC::kGPU){
    SetTransport(mode);
    auto& eyes=mapping.load()->eyes;
    // Make both eyes busy before replacing either published descriptor.
    for(unsigned i=0;i<2;++i)if(mask&(1u<<i))InterlockedIncrement(&eyes[i].sequence);
    for(unsigned i=0;i<2;++i)if(mask&(1u<<i)){
        auto& eye=eyes[i];
        eye.transport=VRIPC::kGPU;eye.transportEpoch=transportEpoch;
        eye.gpuSlot=images[i].slot;eye.metadata=images[i].metadata;
    }
    MemoryBarrier();
    for(unsigned i=0;i<2;++i)if(mask&(1u<<i))InterlockedIncrement(&eyes[i].sequence);
}
bool PublishReadyOn12Pair(unsigned epoch){
    if(!gpu||!gpu->active||!gpu->HostReady()||
       GPUFrame::Atomic(gpu->shared->acceptedGeneration)!=LONG(gpu->generation))return false;
    if(!queuedOn12Pairs[1].eyes[1].metadata.frameId)return false;
    const auto completed=gpu->active->ready->GetCompletedValue();
    if(completed==UINT64_MAX)return false;
    for(int i=1;i>=0;--i){
        const auto& pair=queuedOn12Pairs[i].eyes;
        const auto ready=[&](const GPUImage& image){
            if(!image.metadata.frameId||image.epoch!=epoch||image.generation!=gpu->generation)return false;
            auto& slot=gpu->shared->slots[image.slot];
            return GPUFrame::Atomic(slot.state)==GPUFrame::Ready&&slot.generation==image.generation&&
                slot.transportEpoch==epoch&&slot.metadata.frameId==image.metadata.frameId&&slot.value<=completed;
        };
        if(!ready(pair[0])||!ready(pair[1]))continue;
        // A later, unfinished GPU copy must not hide a pair the host can use.
        // Keep its unread slots until the next complete pair is advertised.
        on12PublishedSlots=(1u<<pair[0].slot)|(1u<<pair[1].slot);
        on12PublishedGeneration=gpu->generation;
        PublishGPUImages(3,pair);
        queuedOn12Pairs[0]={};
        if(i==1)queuedOn12Pairs[1]={};
        return true;
    }
    return false;
}
bool PublishReadyShared9(unsigned epoch){
    const auto pair=shared9Publications.Latest(epoch,[&](auto slot,auto id,auto expected){return shared9->Ready(slot,id,expected);});
    if(pair.left==SharedD3D9::Slots)return false;
    const unsigned slots[]{pair.left,pair.right};
    GPUImage eyes[2]{};
    for(unsigned i=0;i<2;++i)
        eyes[i]={shared9Publications.frames[slots[i]].metadata,SharedD3D9::SlotTag|slots[i],epoch,0};
    shared9->SetProtectedSlots((1u<<pair.left)|(1u<<pair.right));
    PublishGPUImages(3,eyes,Shared9Transport);
    shared9Publications.published=eyes[1].metadata.frameId;
    shared9Published+=pair.left==pair.right?1:2;
    shared9AwaitingPublication=false;
    return true;
}
int QueueShared9(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned mask,
                 const VRIPC::EyeMetadata& meta,bool paired){
    if(!shared9||!shared9Enabled.load()||VRIPC::RecorderActive(GetCurrentProcessId()))return -1;
    const auto epoch=EpochFor(Shared9Transport);
    // The right slot was reserved by the left pass. Use this poll after
    // Present, when the GPU has had a chance to complete this pair.
    if((!paired||mask!=2)&&shared9->MatchesSource(device,meta.width,meta.height)){
        shared9->Poll();
        SynchronizeShared9Revision();
        if(shared9Publications.kind==meta.poseValid&&shared9Publications.paired==paired)PublishReadyShared9(epoch);
    }
    unsigned slot=0;
    auto result=shared9->Try(device,back,mask,meta,epoch,slot,paired);
    SynchronizeShared9Revision();
    if(result!=1)return result;
    shared9Publications.Queue(slot,mask,meta,epoch,paired);
    if(paired){
        if(mask==1){shared9PairLeft=meta.frameId;shared9PairRight=0;}
        else shared9PairRight=meta.frameId;
    }
    const auto now=GetTickCount();
    if(!shared9AwaitingPublication||DWORD(now-shared9LastQueue)>500){
        shared9WaitingSince=now;shared9AwaitingPublication=true;
    }
    shared9LastQueue=now;
    if(DWORD(now-shared9WaitingSince)<SharedD3D9::Producer::StallThreshold(paired))return 1;
    shared9->RejectStalledPublication();
    SynchronizeShared9Revision();
    return -1;
}
void CopyCPUImage(VRIPC::EyeFrame& eye,const VRIPC::EyeMetadata& meta,
                  const std::uint8_t* pixels,unsigned stride,bool opaque){
    eye.transport=VRIPC::kCPU;eye.transportEpoch=transportEpoch;eye.gpuSlot=0;
    eye.metadata=meta;
    FrameCopy::BGRA(eye.pixels,pixels,meta.width,meta.height,stride,opaque);
}
void Log(const char* text) {if(logCallback)logCallback(text);}
LONG Read(volatile LONG& value) {return InterlockedCompareExchange(&value,0,0);}
bool OpenMapping() {
    if(mapping.load())return true;
    wchar_t name[100];VRIPC::MappingName(name,100,GetCurrentProcessId());
    VRIPC::SharedFrames* frames=nullptr;
    if(!VRIPC::CreateMapping(name,GetCurrentProcessId(),mapHandle,frames)) {
        bridgeError=static_cast<LONG>(GetLastError());
        Log("VR IPC reservation failed or the session name is already in use.");return false;
    }
    committedPixels[0]=committedPixels[1]=0;
    if(gpuEnabled.load()&&!gpu){gpu=new GPUFrame::Producer;gpu->Open(GetCurrentProcessId());}
    if(shared9Enabled.load()&&!shared9){shared9=new SharedD3D9::Producer;shared9->Open();}
    for(auto& eye:frames->eyes)eye.transportEpoch=transportEpoch;
    mapping=frames;return true;
}
bool Start() {
    if(!OpenMapping())return false;
    auto* frames=mapping.load();
    AcquireSRWLockExclusive(&publishLock);
    ClearGPUScenePair();ClearQueuedOn12Pairs();ClearShared9Publications();cpuLeft.Clear();
    InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->shutdown,0);
    InterlockedExchange(&frames->captureEnabled,1);InterlockedExchange(&frames->hostError,0);
    InterlockedExchange(&frames->hostSubmittedFrames,0);
    InterlockedExchange(&frames->hostVisible,0);InterlockedExchange(&frames->hostHmdPresent,0);
    InterlockedExchange(&frames->hostHeartbeatTick,0);
    InterlockedExchange(&frames->eyes[0].sequence,0);InterlockedExchange(&frames->eyes[1].sequence,0);
    ReleaseSRWLockExclusive(&publishLock);
    wchar_t command[MAX_PATH*2+100]{};
    if(backend==VRBackend::Kind::OpenXR)
        swprintf(command,MAX_PATH*2+100,L"\"%ls\" --pid %lu --output \"%ls\"",hostPath,GetCurrentProcessId(),packageFolder);
    else swprintf(command,MAX_PATH*2+100,L"\"%ls\" --pid %lu",hostPath,GetCurrentProcessId());
    std::vector<wchar_t> environment;
    DWORD flags=CREATE_NO_WINDOW;
    if(backend==VRBackend::Kind::OpenXR) {
        const auto selected=VRBackend::LoadOpenXRRuntimeJson(packageFolder);
        if(!selected.valid) {
            bridgeError=static_cast<LONG>(selected.errorCode?selected.errorCode:ERROR_INVALID_DATA);
            InterlockedExchange(&frames->captureEnabled,0);
            Log(MetaRuntime::Utf8(L"OpenXR host was not started: "+selected.error).c_str());return false;
        }
        if(selected.specified) {
            auto* inherited=GetEnvironmentStringsW();
            if(!inherited) {
                bridgeError=static_cast<LONG>(GetLastError());InterlockedExchange(&frames->captureEnabled,0);
                Log("Cannot copy the game environment for the selected OpenXR runtime. Restart the game and retry.");return false;
            }
            environment=VRBackend::BuildOpenXRHostEnvironment(inherited,selected);FreeEnvironmentStringsW(inherited);
            flags|=CREATE_UNICODE_ENVIRONMENT;
            Log(selected.path.empty()?"OpenXR host will use the Windows active runtime; an inherited runtime override was removed for this host.":
                "OpenXR host will use the runtime manifest selected in Blood Money VR settings; Windows runtime selection is unchanged.");
        }
    }
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(hostPath,command,nullptr,nullptr,FALSE,flags,environment.empty()?nullptr:environment.data(),nullptr,&startup,&process)) {
        bridgeError=static_cast<LONG>(GetLastError());InterlockedExchange(&frames->captureEnabled,0);
        Log(backend==VRBackend::Kind::Meta?"Cannot start MetaVRHost.exe; keep it beside the camera DLL.":"Cannot start OpenXRVRHost.exe; keep it and openxr_loader.dll beside the camera DLL.");return false;
    }
    CloseHandle(process.hThread);hostProcess=process.hProcess;hostRunning=true;closing=false;bridgeError=0;
    Log(backend==VRBackend::Kind::Meta?"Meta VR host started; awaiting D3D11 swapchains and headset focus.":"OpenXR host started; awaiting the active runtime, swapchains and headset focus.");return true;
}
}
void Initialize(const wchar_t* folder,LogCallback callback) {
    logCallback=callback;swprintf(packageFolder,MAX_PATH,L"%ls",folder);SetBackend(VRBackend::Kind::Meta);
}
void SetGPUTransport(bool enable,bool enableShared9){gpuEnabled=enable;shared9Enabled=enable&&enableShared9;}
bool GPUEnabled(){return gpuEnabled.load()&&(backend==VRBackend::Kind::OpenXR||backend==VRBackend::Kind::Meta)&&Ready();}
void ResetGPU(){
    AcquireSRWLockExclusive(&publishLock);
    ClearGPUScenePair();ClearQueuedOn12Pairs();cpuLeft.Clear();
    if(gpu)gpu->Invalidate();
    if(shared9){shared9->Invalidate();SynchronizeShared9Revision();}
    if(mapping.load())SetTransport(VRIPC::kCPU);
    ReleaseSRWLockExclusive(&publishLock);
}
int PublishGPU(unsigned mask,IDirect3DDevice9* device,IDirect3DSurface9* back,
               const VRIPC::EyeMetadata& meta,bool stageScenePair){
    if(!GPUEnabled()||!gpu||!device||!back||(mask!=1&&mask!=2&&mask!=3))return -1;
    std::size_t bytes=0;
    if(!VRIPC::ImageBytes(meta.width,meta.height,meta.stride,bytes)||
       (meta.poseValid!=VRIPC::kSceneFrame&&meta.poseValid!=VRIPC::kUiFrame&&meta.poseValid!=VRIPC::kScopeFrame&&meta.poseValid!=VRIPC::kContextFrame)||
       (meta.poseValid!=VRIPC::kUiFrame&&meta.poseValid!=VRIPC::kContextFrame&&!ValidFov(meta.fov)))return -1;
    {
        GPUBufferProfile::Scope timing(GPUBufferProfile::GPUPublishLock);
        AcquireSRWLockExclusive(&publishLock);
    }
    if(!GPUEnabled()){ReleaseSRWLockExclusive(&publishLock);return -1;}
    const bool paired=stageScenePair&&mask!=3&&meta.poseValid==VRIPC::kSceneFrame;
    const auto sharedResult=QueueShared9(device,back,mask,meta,paired);
    if(sharedResult>=0){
        ClearGPUScenePair();ClearQueuedOn12Pairs();
        ReleaseSRWLockExclusive(&publishLock);
        return sharedResult;
    }
    const auto epoch=EpochFor(VRIPC::kGPU);
    unsigned slot=0;
    if(!paired)ClearQueuedOn12Pairs();
    else if(gpu->active&&gpu->active->identity==device&&gpu->active->width==meta.width&&gpu->active->height==meta.height&&
            !VRIPC::RecorderActive(GetCurrentProcessId()))PublishReadyOn12Pair(epoch);
    const auto protect=on12PublishedGeneration==gpu->generation?on12PublishedSlots:0u;
    if(!paired||mask==1)ClearGPUScenePair();
    if(paired&&mask==2&&(!pendingPair[0].metadata.frameId||pendingPair[0].epoch!=epoch||
       pendingPair[0].metadata.frameId>=meta.frameId||pendingPair[0].generation!=gpu->generation||pendingPair[0].metadata.width!=meta.width||
       pendingPair[0].metadata.height!=meta.height)){
        ClearGPUScenePair();
        ReleaseSRWLockExclusive(&publishLock);
        return -1;
    }
    struct StageScope : GPUBufferProfile::Scope {
        explicit StageScope(GPUFrame::CaptureStage stage)
            : Scope(stage==GPUFrame::CaptureStage::Unwrap?GPUBufferProfile::GPUUnwrap:
                    stage==GPUFrame::CaptureStage::Submit?GPUBufferProfile::GPUSubmit:GPUBufferProfile::GPUReturn) {}
    };
    const auto result=GPUEnabled()?gpu->Try<StageScope>(device,back,mask,meta,epoch,slot,protect):GPUFrame::PublishResult::Fallback;
    if(result==GPUFrame::PublishResult::Published){
        ClearShared9Publications();
        const GPUImage image{meta,slot,epoch,gpu->generation};
        if(paired)pendingPair[mask==1?0:1]=image;
        else {const GPUImage eyes[]{image,image};PublishGPUImages(mask,eyes);}
    }else if(paired)ClearGPUScenePair();
    ReleaseSRWLockExclusive(&publishLock);
    return result==GPUFrame::PublishResult::Published?1:result==GPUFrame::PublishResult::Busy?0:-1;
}
bool FinishScenePair(bool complete){
    AcquireSRWLockExclusive(&publishLock);
    const bool confirm=complete&&gpu&&ScenePair::Complete(pendingPair[0].metadata.frameId,pendingPair[1].metadata.frameId)&&
       pendingPair[0].generation==gpu->generation&&pendingPair[1].generation==gpu->generation&&
       pendingPair[0].epoch==pendingPair[1].epoch&&GPUEnabled();
    bool publish=false;
    if(confirm){
        const auto epoch=pendingPair[0].epoch;
        // Two slots per eye bound the number of complete pairs that can still
        // be awaiting the GPU. Keep the older one until the newer is usable.
        queuedOn12Pairs[0]=queuedOn12Pairs[1];
        queuedOn12Pairs[1]={{pendingPair[0],pendingPair[1]}};
        publish=PublishReadyOn12Pair(epoch);
    }
    // Poll once after the native replay has finished. A completed right
    // fence also covers the left copy; otherwise leave the last pair visible.
    if(complete&&shared9&&shared9PairLeft&&shared9PairRight&&GPUEnabled()){
        shared9Publications.Confirm(shared9PairLeft,shared9PairRight);
        shared9->Poll();
        SynchronizeShared9Revision();
        if(PublishReadyShared9(EpochFor(Shared9Transport)))publish=true;
    }
    if(shared9)shared9->CancelPair();
    shared9PairLeft=shared9PairRight=0;
    ClearGPUScenePair();cpuLeft.Clear();
    ReleaseSRWLockExclusive(&publishLock);
    return publish;
}
bool SetBackend(VRBackend::Kind selected) {
    if(hostProcess||requested.load()||(selected!=VRBackend::Kind::Meta&&selected!=VRBackend::Kind::OpenXR))return false;
    if(swprintf(hostPath,MAX_PATH,L"%ls\\%ls",packageFolder,selected==VRBackend::Kind::Meta?L"MetaVRHost.exe":L"OpenXRVRHost.exe")<0)return false;
    backend=selected;bridgeError=0;
    if(auto* frames=mapping.load()){
        AcquireSRWLockExclusive(&publishLock);
        InterlockedExchange(&frames->captureEnabled,0);InterlockedExchange(&frames->hostReady,0);
        InterlockedExchange(&frames->hostError,0);InterlockedExchange(&frames->hostSubmittedFrames,0);
        InterlockedExchange(&frames->hostHeartbeatTick,0);InterlockedExchange(&frames->hostVisible,0);
        InterlockedExchange(&frames->hostHmdPresent,0);
        ReleaseSRWLockExclusive(&publishLock);
    }
    return true;
}
bool Requested() {return requested.load();}
bool Stopped() {return !hostProcess&&!requested.load();}
void Request(bool enable) {requested=enable;}
void Tick() {
    auto* frames=mapping.load();
    if(hostProcess&&WaitForSingleObject(hostProcess,0)==WAIT_OBJECT_0) {
        DWORD exitCode=0;GetExitCodeProcess(hostProcess,&exitCode);CloseHandle(hostProcess);hostProcess=nullptr;
        hostRunning=false;
        if(frames){InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->captureEnabled,0);}
        if(!closing&&requested.load()) {
            bridgeError=frames&&Read(frames->hostError)?Read(frames->hostError):static_cast<LONG>(exitCode?exitCode:ERROR_PROCESS_ABORTED);
            const auto now=GetTickCount();
            if(backend==VRBackend::Kind::OpenXR&&bridgeError==VRIPC::kOpenXRRebaseRequired&&
               (!retriedOrigin||now-lastOriginRestart>=10000)){
                retriedOrigin=true;lastOriginRestart=now;
                Log("Restarting OpenXR after an untracked origin change. Game and controller calibration will renew.");
            }else {
                requested=false;Log("VR host exited. See its log/status, then press F9 to retry.");
            }
        } else Log("VR host stopped.");
        closing=false;
    }
    if(hostProcess&&!requested.load()&&!closing) {
        closing=true;InterlockedExchange(&frames->captureEnabled,0);InterlockedExchange(&frames->shutdown,1);
        Log("Headset output stopping; desktop camera remains available.");
    }
    if(!hostProcess&&requested.load()&&!Start())requested=false;
}
bool Ready() {
    auto* frames=mapping.load();
    return frames&&requested.load()&&Read(frames->captureEnabled)&&!Read(frames->shutdown)&&Read(frames->hostReady)&&
        GetTickCount()-static_cast<DWORD>(Read(frames->hostHeartbeatTick))<3000;
}
bool EyeConfig(int eye,float* offset,float* fov) {
    if(eye<0||eye>1||!Ready())return false;
    auto* frames=mapping.load();
    std::memcpy(offset,frames->eyeOffset[eye],3*sizeof(float));std::memcpy(fov,frames->eyeFov[eye],4*sizeof(float));
    for(int i=0;i<3;++i)if(!std::isfinite(offset[i])||std::fabs(offset[i])>0.2f)return false;
    return ValidFov(fov)&&Ready();
}
bool PublishCpuScenePair(const VRIPC::EyeMetadata& left,const VRIPC::EyeMetadata& right,
                         const std::uint8_t* leftPixels,const std::uint8_t* rightPixels,std::uint32_t sourceStride) {
    std::size_t bytes=0;
    if(!leftPixels||!rightPixels||!Ready()||left.width!=right.width||left.height!=right.height||
       left.stride!=right.stride||left.poseValid!=VRIPC::kSceneFrame||right.poseValid!=VRIPC::kSceneFrame||
       !ScenePair::Complete(left.frameId,right.frameId)||!ValidFov(left.fov)||!ValidFov(right.fov)||
       !VRIPC::ImageBytes(left.width,left.height,left.stride,bytes)||
       !FrameCopy::ValidLayout(left.width,left.height,sourceStride))return false;
    AcquireSRWLockExclusive(&publishLock);
    if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return false;}
    auto& eyes=mapping.load()->eyes;
    if(!VRIPC::CommitEyePixels(eyes[0],bytes,committedPixels[0])||
       !VRIPC::CommitEyePixels(eyes[1],bytes,committedPixels[1])){
        bridgeError=static_cast<LONG>(GetLastError());ReleaseSRWLockExclusive(&publishLock);return false;
    }
    ClearGPUScenePair();cpuLeft.Clear();SetTransport(VRIPC::kCPU);
    for(auto& eye:eyes)InterlockedIncrement(&eye.sequence);
    CopyCPUImage(eyes[0],left,leftPixels,sourceStride,true);
    CopyCPUImage(eyes[1],right,rightPixels,sourceStride,true);
    for(auto& eye:eyes)InterlockedIncrement(&eye.sequence);
    ReleaseSRWLockExclusive(&publishLock);
    return true;
}
bool Publish(int eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels,
             std::uint32_t sourceStride,bool forceOpaque,bool stageScenePair) {
    if(!sourceStride)sourceStride=metadata.stride;
    std::size_t bytes=0;
    if(eye<0||eye>1||!Ready()||!pixels||!VRIPC::ImageBytes(metadata.width,metadata.height,metadata.stride,bytes)||
       !FrameCopy::ValidLayout(metadata.width,metadata.height,sourceStride)||
       (metadata.poseValid!=VRIPC::kSceneFrame&&metadata.poseValid!=VRIPC::kUiFrame&&metadata.poseValid!=VRIPC::kScopeFrame&&metadata.poseValid!=VRIPC::kContextFrame)||
       (metadata.poseValid!=VRIPC::kUiFrame&&metadata.poseValid!=VRIPC::kContextFrame&&!ValidFov(metadata.fov)))return false;
    AcquireSRWLockExclusive(&publishLock);
    if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return false;}
    ClearGPUScenePair();
    auto& eyes=mapping.load()->eyes;
    const bool paired=stageScenePair&&metadata.poseValid==VRIPC::kSceneFrame;
    if(!paired||eye==0)cpuLeft.Clear();
    if(paired&&eye==0){
        if(cpuLeft.Stage(metadata,pixels,bytes,sourceStride,forceOpaque)){
            ReleaseSRWLockExclusive(&publishLock);
            return true;
        }
        // Resuming the existing single-eye path is cheaper than retrying a
        // failed large allocation every frame.
        cpuLeft.exposed=true;
    }
    const bool finishPair=paired&&eye==1&&!cpuLeft.exposed;
    if(finishPair&&(!cpuLeft.metadata.frameId||cpuLeft.metadata.frameId>=metadata.frameId||
       cpuLeft.metadata.width!=metadata.width||cpuLeft.metadata.height!=metadata.height)){
        cpuLeft.Clear();
        ReleaseSRWLockExclusive(&publishLock);
        return false;
    }
    auto& frame=eyes[eye];
    if(!VRIPC::CommitEyePixels(frame,bytes,committedPixels[eye])||
       (finishPair&&!VRIPC::CommitEyePixels(eyes[0],bytes,committedPixels[0]))){
        bridgeError=static_cast<LONG>(GetLastError());ReleaseSRWLockExclusive(&publishLock);return false;
    }
    SetTransport(VRIPC::kCPU);
    if(finishPair)InterlockedIncrement(&eyes[0].sequence);
    InterlockedIncrement(&frame.sequence);
    if(finishPair){
        CopyCPUImage(eyes[0],cpuLeft.metadata,cpuLeft.pixels.get(),cpuLeft.metadata.stride,cpuLeft.opaque);
        cpuLeft.Clear();
    }
    CopyCPUImage(frame,metadata,pixels,sourceStride,forceOpaque);
    if(finishPair)InterlockedIncrement(&eyes[0].sequence);
    InterlockedIncrement(&frame.sequence);ReleaseSRWLockExclusive(&publishLock);return true;
}
void SetPanelSize(unsigned widthMm,unsigned distanceMm) {
    if(auto* shared=mapping.load()){InterlockedExchange(&shared->panelWidthMm,static_cast<LONG>(widthMm));InterlockedExchange(&shared->panelDistanceMm,static_cast<LONG>(distanceMm));}
}
Stats Snapshot() {
    Stats result{};result.requested=requested.load();result.running=hostRunning.load();result.ready=Ready();result.error=bridgeError.load();
    result.gpuRequested=gpuEnabled.load();
    AcquireSRWLockShared(&publishLock);
    result.gpuActive=transport!=VRIPC::kCPU&&Ready();
    if(gpu){result.gpuReason=gpu->reason;result.gpuCopies=gpu->copies;result.gpuBusyDrops=gpu->busy;result.gpuFailures=gpu->failures;}
    if(shared9){
        result.shared9Reason=shared9->reason;result.shared9Published=shared9Published;
        result.shared9EventQueries=shared9->eventQueries;
        result.shared9Queued=shared9->copies;result.shared9Ready=shared9->ready;result.shared9Busy=shared9->busy;
        result.shared9ProducerBusy=shared9->busyProducerPending;result.shared9ConsumerBusy=shared9->busyConsumerPending;
        result.shared9ProtectedBusy=shared9->busyProtectedUnread;
        if(transport==Shared9Transport){
            result.gpuReason=result.shared9Reason;result.gpuCopies=shared9Published;
            result.gpuBusyDrops=shared9->busy;result.gpuFailures=shared9->failures;
        }
    }
    ReleaseSRWLockShared(&publishLock);
    auto* frames=mapping.load();if(!frames)return result;
    if(Read(frames->hostError))result.error=Read(frames->hostError);
    result.submitted=Read(frames->hostSubmittedFrames);result.visible=Read(frames->hostVisible);result.hmdPresent=Read(frames->hostHmdPresent);
    result.leftSequence=Read(frames->eyes[0].sequence);result.rightSequence=Read(frames->eyes[1].sequence);
    if(result.ready) {
        float squared=0;for(int i=0;i<3;++i){float d=frames->eyeOffset[1][i]-frames->eyeOffset[0][i];squared+=d*d;}
        result.ipdMeters=std::sqrt(squared);
    }
    return result;
}
}
