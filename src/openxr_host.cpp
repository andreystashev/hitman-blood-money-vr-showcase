#include "runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_NO_PROTOTYPES
#include "openxr/openxr.h"
#include "openxr/openxr_platform.h"
#include "openxr_policy.hpp"
#include "openxr_upload_cache.hpp"
#include "mono_frame_read.hpp"
#include "gpu_frame_consumer.hpp"
#include "vr_recording.hpp"
#include <memory>
#include "audio_hint.hpp"
#include "host_audio_endpoint.hpp"
#include "../hands/src/hands_ipc.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

static_assert(sizeof(void*)==8,"The OpenXR D3D11 compositor host is x64.");
#include "wgc_frame_consumer.hpp"
#include "frame_metrics.hpp"

namespace {
FILE* logFile=nullptr;
std::wstring outputDirectory;
std::wstring executableDirectory;
void Log(const char* text){std::printf("%s\n",text);std::fflush(stdout);if(logFile){RuntimePaths::Print(logFile,"[%lu] %s\n",GetTickCount(),text);}}
template<class T> void Release(T*& object){if(object){object->Release();object=nullptr;}}
LONG Atomic(volatile LONG& n){return InterlockedCompareExchange(&n,0,0);}
std::int64_t SelectSwapchainFormat(const std::vector<std::int64_t>& formats){
    // Preserve display-encoded game RGB. An RGBA sRGB chain is preferable to
    // a BGRA linear chain; byte-order convenience must not change gamma.
    for(auto choice:{DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                     DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM})
        if(std::find(formats.begin(),formats.end(),choice)!=formats.end())return choice;
    return 0;
}
bool SrgbFormat(std::int64_t format){return format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB||format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;}
const std::array<unsigned char,256>& LinearRgb(){
    static const auto table=[](){std::array<unsigned char,256> values{};
        for(unsigned i=0;i<values.size();++i){const double s=i/255.0;
            values[i]=static_cast<unsigned char>(std::lround(255*(s<=.04045?s/12.92:std::pow((s+.055)/1.055,2.4))));}
        return values;}();return table;
}

#define OPENXR_FUNCTIONS(X) \
 X(EnumerateInstanceExtensionProperties) X(CreateInstance) X(DestroyInstance) X(GetInstanceProperties) \
 X(GetSystem) X(GetSystemProperties) X(EnumerateViewConfigurationViews) X(EnumerateEnvironmentBlendModes) \
 X(GetD3D11GraphicsRequirementsKHR) X(CreateSession) X(DestroySession) X(PollEvent) X(BeginSession) X(EndSession) \
 X(EnumerateReferenceSpaces) X(CreateReferenceSpace) X(DestroySpace) X(LocateSpace) X(LocateViews) \
 X(EnumerateSwapchainFormats) X(CreateSwapchain) X(DestroySwapchain) X(EnumerateSwapchainImages) \
 X(AcquireSwapchainImage) X(WaitSwapchainImage) X(ReleaseSwapchainImage) X(WaitFrame) X(BeginFrame) X(EndFrame) \
 X(StringToPath) X(CreateActionSet) X(DestroyActionSet) X(CreateAction) X(CreateActionSpace) \
 X(SuggestInteractionProfileBindings) X(AttachSessionActionSets) X(SyncActions) \
 X(GetActionStatePose) X(GetActionStateFloat) X(GetActionStateBoolean) X(GetActionStateVector2f) X(GetCurrentInteractionProfile)

struct Api {
    HMODULE library=nullptr;
    PFN_xrGetInstanceProcAddr GetInstanceProcAddr=nullptr;
#define DECLARE(name) PFN_xr##name name=nullptr;
    OPENXR_FUNCTIONS(DECLARE)
#undef DECLARE
    ~Api(){if(library)FreeLibrary(library);}
    bool Load(const std::wstring& directory){
        library=LoadLibraryExW((directory+L"openxr_loader.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if(!library){Log("Cannot load the bundled x64 openxr_loader.dll.");return false;}
        GetInstanceProcAddr=reinterpret_cast<PFN_xrGetInstanceProcAddr>(GetProcAddress(library,"xrGetInstanceProcAddr"));
        if(!GetInstanceProcAddr)return false;
        return XR_SUCCEEDED(GetInstanceProcAddr(XR_NULL_HANDLE,"xrEnumerateInstanceExtensionProperties",reinterpret_cast<PFN_xrVoidFunction*>(&EnumerateInstanceExtensionProperties)))&&
            XR_SUCCEEDED(GetInstanceProcAddr(XR_NULL_HANDLE,"xrCreateInstance",reinterpret_cast<PFN_xrVoidFunction*>(&CreateInstance)));
    }
    bool ResolveInstance(XrInstance instance){
#define RESOLVE(name) if(XR_FAILED(GetInstanceProcAddr(instance,"xr" #name,reinterpret_cast<PFN_xrVoidFunction*>(&name)))){Log("OpenXR function unavailable: xr" #name);return false;}
        OPENXR_FUNCTIONS(RESOLVE)
#undef RESOLVE
        return true;
    }
};

// Owns the very same Active mapping used by the Meta relay, with no second
// producer, LibOVR session, synthetic keyboard input, or IPC version change.
struct TrackingPublisher {
    HANDLE mapping=nullptr;HandsIPC::SharedTracking* shared=nullptr;bool claimed=false;
    bool Open(DWORD pid){
        wchar_t name[100];if(!HandsIPC::ActiveMappingName(pid,name,100))return false;
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsIPC::SharedTracking),name);
        if(!mapping)return false;const bool fresh=GetLastError()!=ERROR_ALREADY_EXISTS;
        shared=static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::SharedTracking)));
        if(!shared)return false;
        if(fresh){shared->version=HandsIPC::Version;shared->bytes=sizeof(*shared);shared->gamePid=pid;MemoryBarrier();shared->magic=HandsIPC::Magic;}
        if(!HandsIPC::Compatible(*shared,pid)||Atomic(shared->shutdown))return false;
        const LONG previous=Atomic(shared->hostPid),own=static_cast<LONG>(GetCurrentProcessId());
        if(previous&&previous!=own){
            HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,static_cast<DWORD>(previous));
            const bool dead=process?WaitForSingleObject(process,0)==WAIT_OBJECT_0:GetLastError()==ERROR_INVALID_PARAMETER;
            if(process)CloseHandle(process);if(!dead)return false;
        }
        claimed=InterlockedCompareExchange(&shared->hostPid,own,previous)==previous;return claimed;
    }
    bool Owned()const{return claimed&&shared&&Atomic(shared->hostPid)==static_cast<LONG>(GetCurrentProcessId());}
    void Publish(const Hands::TrackingFrame& frame,bool connected,int error,const char* text){
        if(!Owned())return;
        LONG seq=Atomic(shared->sequence);if(seq&1)++seq;InterlockedExchange(&shared->sequence,seq+1);
        std::memcpy(&shared->frame,&frame,sizeof(frame));shared->connected=connected;shared->error=error;
        std::snprintf(shared->errorText,sizeof(shared->errorText),"source=openxr; %s",text);
        shared->heartbeatTick=static_cast<LONG>(frame.tick);MemoryBarrier();InterlockedExchange(&shared->sequence,seq+2);
    }
    ~TrackingPublisher(){
        if(Owned()){Hands::TrackingFrame empty{};empty.tick=GetTickCount();Publish(empty,false,-92009,"OpenXR host stopped.");InterlockedCompareExchange(&shared->hostPid,0,GetCurrentProcessId());}
        if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);
    }
};

struct Source {
    HANDLE mapping=nullptr,process=nullptr;VRIPC::SharedFrames* shared=nullptr;DWORD pid=0;bool compatible=false;
    ~Source(){if(shared){if(compatible)InterlockedExchange(&shared->hostReady,0);UnmapViewOfFile(shared);}if(mapping)CloseHandle(mapping);if(process)CloseHandle(process);}
    bool Open(DWORD gamePid){
        pid=gamePid;process=OpenProcess(SYNCHRONIZE,FALSE,pid);if(!process)return false;
        wchar_t name[100];VRIPC::MappingName(name,100,pid);const DWORD start=GetTickCount();
        do{mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);if(mapping)break;
            if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT)break;Sleep(30);
        }while(GetTickCount()-start<5000);
        if(!mapping)return false;
        shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
        if(!VRIPC::Compatible(shared,pid))return false;
        compatible=true;InterlockedExchange(&shared->hostReady,0);InterlockedExchange(&shared->hostError,0);return true;
    }
    bool Running()const{return shared&&Atomic(shared->captureEnabled)&&!Atomic(shared->shutdown)&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;}
};
std::shared_ptr<ID3D11Texture2D> HoldGPUImage(ID3D11Texture2D* image,const std::shared_ptr<GPUFrame::ImageLease>& lease){
    if(lease)return {lease,image};
    image->AddRef();return {image,[](ID3D11Texture2D* texture){texture->Release();}};
}
struct CapturedEye {
    OpenXRPolicy::Eye policy{};LONG sequence=0;std::vector<unsigned char> pixels,scratch;
    LONG duplicateSequence=0;
    unsigned transportEpoch=0;std::shared_ptr<ID3D11Texture2D> gpuTexture;
    std::shared_ptr<GPUFrame::ImageLease> gpuLease;
    bool wgc=false;
    bool Read(const VRIPC::EyeFrame& input,DWORD minimumTick,GPUFrame::Consumer* gpu=nullptr,unsigned eyeIndex=0,const CapturedEye* monoCache=nullptr){
        auto* counter=const_cast<volatile LONG*>(&input.sequence);const LONG before=Atomic(*counter);
        if(!before||(before&1))return false;
        const auto epoch=input.transportEpoch,transport=input.transport,slot=input.gpuSlot;
        if(before==sequence&&epoch==transportEpoch){policy.available=true;return false;}
        VRIPC::EyeMetadata metadata{};std::memcpy(&metadata,&input.metadata,sizeof(metadata));
        MemoryBarrier();if(Atomic(*counter)!=before||input.transportEpoch!=epoch||input.transport!=transport)return false;
        if(!OpenXRPolicy::ValidMetadata(metadata)||static_cast<LONG>(metadata.tick-minimumTick)<0||
           (wgc&&metadata.frameId<=policy.metadata.frameId))return false;
        if(transport==VRIPC::kGPU){
            ID3D11Texture2D* image=nullptr;std::shared_ptr<GPUFrame::ImageLease> lease;
            const bool mono=metadata.poseValid==VRIPC::kUiFrame||metadata.poseValid==VRIPC::kContextFrame||metadata.poseValid==VRIPC::kScopeFrame;
            // The right cache may have acquired this mono publication while
            // its left seqlock was busy. Share that lease instead of trying to
            // claim its already-Reading slot and pinning both left-ring slots.
            if(mono&&monoCache&&monoCache->gpuLease&&monoCache->gpuTexture&&
                monoCache->transportEpoch==epoch&&monoCache->gpuLease->slotIndex==slot&&
                std::memcmp(&monoCache->policy.metadata,&metadata,sizeof(metadata))==0){
                lease=monoCache->gpuLease;image=monoCache->gpuTexture.get();
            }else if(!gpu||!gpu->Read(eyeIndex,slot,epoch,metadata,image,gpuTexture.get(),&lease))return false;
            MemoryBarrier();if(Atomic(*counter)!=before||input.transportEpoch!=epoch)return false;
            gpuTexture=HoldGPUImage(image,lease);
            gpuLease=std::move(lease);wgc=false;
            pixels.clear();sequence=before;transportEpoch=epoch;policy.metadata=metadata;policy.available=true;return true;
        }
        if(transport!=VRIPC::kCPU)return false;
        try {scratch.resize(static_cast<std::size_t>(metadata.stride)*metadata.height);}catch(...){return false;}
        std::memcpy(scratch.data(),input.pixels,scratch.size());
        MemoryBarrier();const LONG after=Atomic(*counter);if(before!=after||(after&1)||input.transportEpoch!=epoch)return false;
        pixels.swap(scratch);gpuTexture.reset();gpuLease.reset();wgc=false;sequence=after;transportEpoch=epoch;policy.metadata=metadata;policy.available=true;return true;
    }
};
bool PublishedScene(const VRIPC::EyeFrame& eye,unsigned epoch){
    auto& sequence=const_cast<volatile LONG&>(eye.sequence);
    const LONG before=Atomic(sequence);
    if(!before||(before&1))return false;
    const bool scene=eye.transportEpoch==epoch&&eye.metadata.poseValid==VRIPC::kSceneFrame;
    MemoryBarrier();return scene&&Atomic(sequence)==before;
}
struct GPUSceneSource {
    LONG sequence=0;
    unsigned epoch=0,slot=0;
    VRIPC::EyeMetadata metadata{};
};
bool PreviewGPUSceneEye(const VRIPC::EyeFrame& input,DWORD minimumTick,GPUSceneSource& source){
    auto& sequence=const_cast<volatile LONG&>(input.sequence);
    const LONG before=Atomic(sequence);
    if(!before||(before&1)||input.transport!=VRIPC::kGPU)return false;
    source.sequence=before;source.epoch=input.transportEpoch;source.slot=input.gpuSlot;
    std::memcpy(&source.metadata,&input.metadata,sizeof(source.metadata));
    MemoryBarrier();
    return Atomic(sequence)==before&&
        (source.slot&SharedD3D9::SlotTag? (source.slot&~SharedD3D9::SlotTag)<SharedD3D9::Slots:source.slot<GPUFrame::SlotCount)&&
        source.metadata.poseValid==VRIPC::kSceneFrame&&
        static_cast<LONG>(source.metadata.tick-minimumTick)>=0&&OpenXRPolicy::ValidMetadata(source.metadata);
}
bool PreviewGPUScenePair(const VRIPC::SharedFrames& shared,DWORD minimumTick,GPUSceneSource (&source)[2]){
    return PreviewGPUSceneEye(shared.eyes[0],minimumTick,source[0])&&PreviewGPUSceneEye(shared.eyes[1],minimumTick,source[1])&&
        source[0].epoch==source[1].epoch&&source[0].slot!=source[1].slot&&
        ((source[0].slot^source[1].slot)&SharedD3D9::SlotTag)==0&&
        source[0].metadata.width==source[1].metadata.width&&source[0].metadata.height==source[1].metadata.height&&
        ScenePair::Stamped(source[0].metadata.frameId)&&ScenePair::Complete(source[0].metadata.frameId,source[1].metadata.frameId);
}
bool ReadGPUScenePair(const VRIPC::SharedFrames& shared,CapturedEye (&eyes)[2],DWORD minimumTick,GPUFrame::Consumer& gpu){
    GPUSceneSource source[2]{};
    if(!PreviewGPUScenePair(shared,minimumTick,source))return false;
    const bool shared9=(source[0].slot&SharedD3D9::SlotTag)!=0;
    GPUFrame::Consumer::On12Read read[2]{};
    for(unsigned i=0;i<2;++i){
        const auto& frame=source[i];
        read[i].slot=frame.slot;read[i].epoch=frame.epoch;read[i].metadata=frame.metadata;
        read[i].preserve=eyes[i].gpuTexture.get();
        read[i].cached=eyes[i].sequence==frame.sequence&&eyes[i].transportEpoch==frame.epoch&&eyes[i].gpuTexture;
    }
    // A complete publication that is still in flight owns this poll. Falling
    // through to single-eye reads could consume the ready half of the pair.
    if(!shared9&&!gpu.ReadOn12Pair(read))return true;
    CapturedEye staged[2]{};
    for(unsigned i=0;i<2;++i){
        const auto& frame=source[i];
        if(read[i].cached){
            staged[i].gpuTexture=eyes[i].gpuTexture;
            staged[i].gpuLease=eyes[i].gpuLease;
        }else{
            if(shared9&&!gpu.Read(i,frame.slot,frame.epoch,frame.metadata,read[i].output,read[i].preserve,nullptr,true)){
                gpu.FlushShared9Reads();
                return true;
            }
            staged[i].gpuLease=std::move(read[i].lease);
            staged[i].gpuTexture=HoldGPUImage(read[i].output,staged[i].gpuLease);
        }
        staged[i].sequence=frame.sequence;staged[i].transportEpoch=frame.epoch;staged[i].policy={true,frame.metadata};
    }
    if(shared9)gpu.FlushShared9Reads();
    const auto epoch=source[0].epoch;
    if(!PublishedScene(shared.eyes[0],epoch)||!PublishedScene(shared.eyes[1],epoch))return true;
    MemoryBarrier();
    if(shared.eyes[0].transportEpoch!=epoch||shared.eyes[1].transportEpoch!=epoch)return true;
    // Replace the pair together. An unavailable slot leaves both old copies intact.
    for(unsigned i=0;i<2;++i)eyes[i]=std::move(staged[i]);
    return true;
}
void ReadEyes(const VRIPC::SharedFrames& shared,CapturedEye (&eyes)[2],DWORD minimumTick,
              std::uint64_t& duplicateReads,std::uint64_t& duplicateBytes,GPUFrame::Consumer* gpu=nullptr){
    const auto epoch=shared.eyes[0].transportEpoch;
    if(eyes[0].transportEpoch!=epoch){eyes[0]={};eyes[1]={};eyes[0].transportEpoch=eyes[1].transportEpoch=epoch;}
    if(gpu&&shared.eyes[0].transport==VRIPC::kGPU&&ReadGPUScenePair(shared,eyes,minimumTick,*gpu))return;
    eyes[0].Read(shared.eyes[0],minimumTick,gpu,0,&eyes[1]);
    if(const LONG duplicate=MonoFrameRead::Duplicate(shared.eyes[1],eyes[0].policy.metadata,eyes[0].policy.available)){
        // Do not let an old scope/menu in the omitted slot take priority
        // when the first returning scene eye replaces the current mono frame.
        eyes[1].policy.available=false;
        if(duplicate!=eyes[1].sequence&&duplicate!=eyes[1].duplicateSequence){
            ++duplicateReads;
            duplicateBytes+=std::uint64_t(eyes[0].policy.metadata.stride)*eyes[0].policy.metadata.height;
        }
        eyes[1].duplicateSequence=duplicate;
        // A cached right mono source may lease one of the LEFT producer slots.
        // It is no longer consumed: retaining it can pin both left slots and
        // force the watchdog's CPU fallback. The XR swapchain owns its copy.
        if(eyes[1].gpuTexture||eyes[1].gpuLease){
            eyes[1].gpuTexture.reset();eyes[1].gpuLease.reset();eyes[1].sequence=0;
        }
    }else eyes[1].Read(shared.eyes[1],minimumTick,gpu,1);
    // Complete Shared9 reads even when OpenXR skips uploading this frame.
    // Mono surfaces must release their source slots just like scene pairs.
    if(gpu)gpu->FlushShared9Reads();
    MemoryBarrier();if(shared.eyes[0].transportEpoch!=epoch){eyes[0].policy.available=eyes[1].policy.available=false;}
    for(auto& eye:eyes)if(eye.transportEpoch!=epoch)eye.policy.available=false;
}
bool StableSceneRead(const VRIPC::SharedFrames& shared,const CapturedEye (&eyes)[2]){
    if(eyes[0].wgc||eyes[1].wgc)return eyes[0].wgc&&eyes[1].wgc;
    const ScenePair::Publication source[2]={{eyes[0].sequence,eyes[0].transportEpoch},{eyes[1].sequence,eyes[1].transportEpoch}};
    if(ScenePair::Stable(shared,source))return true;
    const auto& left=eyes[0].policy;
    const auto& right=eyes[1].policy;
    const auto epoch=source[0].epoch;
    // Exact pair IDs establish coherence after both individually verified
    // copies. A faster producer can already be publishing the next pair.
    if(!left.available||!right.available||left.metadata.poseValid!=VRIPC::kSceneFrame||right.metadata.poseValid!=VRIPC::kSceneFrame||
       !ScenePair::Stamped(left.metadata.frameId)||!ScenePair::Complete(left.metadata.frameId,right.metadata.frameId)||
       !source[0].sequence||!source[1].sequence||epoch!=source[1].epoch)return false;
    // A newer menu, scope or transport switch takes priority over the cache.
    if(!PublishedScene(shared.eyes[0],epoch)||!PublishedScene(shared.eyes[1],epoch))return false;
    MemoryBarrier();return shared.eyes[0].transportEpoch==epoch&&shared.eyes[1].transportEpoch==epoch;
}

struct Actions {
    XrActionSet set=XR_NULL_HANDLE;XrPath hand[2]{};XrAction pose{},aimPose{},trigger{},grip{},gripClick{},stick{},primary{},secondary{},click{},menu{};
    XrSpace spaces[2]{},aimSpaces[2]{};
};
struct Chain {
    XrSwapchain handle=XR_NULL_HANDLE;std::vector<XrSwapchainImageD3D11KHR> images;unsigned width=0,height=0;
    OpenXRUpload::LastReleased uploaded;
    std::vector<std::shared_ptr<GPUFrame::UploadTarget>> gpuTargets;
};
struct OpenXRRenderer {
    Api api;XrInstance instance=XR_NULL_HANDLE;XrSystemId system=XR_NULL_SYSTEM_ID;XrSession session=XR_NULL_HANDLE;
    PFN_xrGetAudioOutputDeviceGuidOculus getAudioOutput=nullptr;
    std::wstring RuntimeAudioEndpoint(){
        wchar_t value[XR_MAX_AUDIO_DEVICE_STR_SIZE_OCULUS]{};
        if(getAudioOutput&&XR_SUCCEEDED(getAudioOutput(instance,value))&&value[0]&&!value[XR_MAX_AUDIO_DEVICE_STR_SIZE_OCULUS-1])return value;
        return {};
    }
    XrSpace world=XR_NULL_HANDLE,view=XR_NULL_HANDLE;XrSessionState state=XR_SESSION_STATE_UNKNOWN;
    XrEnvironmentBlendMode blend=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;bool running=false,quit=false,frameBegun=false,configured=false;
    unsigned originEpoch=0;float localFloorOffset=0;bool everConfigured=false,completedScenePairs=false;XrTime earliestCalibrationTime=0;
    XrReferenceSpaceCreateInfo worldReference{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    XrPosef lastWorldHead{};XrTime lastWorldHeadTime=0;
    std::vector<XrEventDataReferenceSpaceChangePending> referenceChanges;
    ID3D11Device* device=nullptr;ID3D11DeviceContext* context=nullptr;Actions actions;Chain chains[2];
    XrViewConfigurationView recommendation[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    float eyeOffset[2][3]{},eyeFov[2][4]{};XrTime displayTime=0;int error=0;char errorText[512]="Starting OpenXR.";
    XrCompositionLayerProjectionView projectionViews[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    enum class Layer { None,Scene,Scope,Quad } layer=Layer::None;
    std::uint64_t submitted=0,sceneSourceUpdates=0,deferredScenePairs=0,lastSceneFrameId[2]{};std::int64_t format=0;bool rgba=false;std::vector<unsigned char> conversion;
    FrameMetrics::RateWindow submitRate,sceneRate;
    DWORD sourcePid=0;bool skipUnchangedUploads=true;
    std::uint64_t uploadCalls=0,skippedUploads=0,uploadedBytes=0;double uploadTotalMs=0,uploadMaxMs=0;
    std::uint64_t duplicateMonoReads=0,duplicateMonoBytes=0;
    const char* gpuReason="disabled";std::uint64_t gpuCopies=0,gpuBytesAvoided=0,gpuUploads=0,cpuUploads=0;
    std::uint64_t wgcPairs=0;
    std::uint64_t gpuDirectReads=0,gpuDirectUploads=0,gpuUploadFallbacks=0;
    std::array<XrPosef,2> currentViews{};Hands::TrackingFrame tracking{};
    const char* mode="waiting";float panelWidth=3.6f,panelDistance=2.0f;bool contextAtHand=false;float contextWidth=.8f;

    bool Check(XrResult result,const char* operation){
        if(XR_SUCCEEDED(result))return true;error=static_cast<int>(result);
        std::snprintf(errorText,sizeof(errorText),"%s failed (%d). Check the active OpenXR runtime and headset connection.",operation,error);Log(errorText);return false;
    }
    bool Failure(int code,const char* text){error=code;std::snprintf(errorText,sizeof(errorText),"%s",text);Log(text);return false;}
    bool Hr(HRESULT result,const char* operation){if(SUCCEEDED(result))return true;char text[200];std::snprintf(text,sizeof(text),"%s failed (0x%08lx).",operation,static_cast<unsigned long>(result));return Failure(-92002,text);}
    void CloseChains(){
        for(auto& c:chains){if(c.handle&&api.DestroySwapchain)api.DestroySwapchain(c.handle);c={};}layer=Layer::None;
    }
    void Close(){
        if(frameBegun)End(nullptr);
        CloseChains();
        if(api.DestroySpace){for(auto& space:actions.spaces)if(space){api.DestroySpace(space);space=XR_NULL_HANDLE;}
            for(auto& space:actions.aimSpaces)if(space){api.DestroySpace(space);space=XR_NULL_HANDLE;}
            if(view)api.DestroySpace(view);if(world)api.DestroySpace(world);}
        view=world=XR_NULL_HANDLE;
        if(session&&api.DestroySession)api.DestroySession(session);session=XR_NULL_HANDLE;
        if(actions.set&&api.DestroyActionSet)api.DestroyActionSet(actions.set);actions={};
        Release(context);Release(device);
        if(instance&&api.DestroyInstance)api.DestroyInstance(instance);instance=XR_NULL_HANDLE;running=false;
    }
    ~OpenXRRenderer(){Close();}
    bool Initialize(bool probe=false){
        if(!api.Load(executableDirectory))return Failure(-92001,"Bundled OpenXR loader is unavailable.");
        std::uint32_t count=0;if(!Check(api.EnumerateInstanceExtensionProperties(nullptr,0,&count,nullptr),"xrEnumerateInstanceExtensionProperties"))return false;
        std::vector<XrExtensionProperties> extensions(count,{XR_TYPE_EXTENSION_PROPERTIES});
        if(!Check(api.EnumerateInstanceExtensionProperties(nullptr,count,&count,extensions.data()),"xrEnumerateInstanceExtensionProperties"))return false;
        bool graphics=false;for(const auto& e:extensions)if(std::strcmp(e.extensionName,XR_KHR_D3D11_ENABLE_EXTENSION_NAME)==0)graphics=true;
        if(!graphics)return Failure(-92003,"The active OpenXR runtime does not expose XR_KHR_D3D11_enable.");
        std::vector<const char*> enabled{XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
        for(const char* optional:{XR_EXT_HP_MIXED_REALITY_CONTROLLER_EXTENSION_NAME,XR_OCULUS_AUDIO_DEVICE_GUID_EXTENSION_NAME})
            for(const auto& extension:extensions)if(std::strcmp(extension.extensionName,optional)==0){enabled.push_back(optional);break;}
        XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
        std::snprintf(create.applicationInfo.applicationName,XR_MAX_APPLICATION_NAME_SIZE,"Blood Money VR");
        std::snprintf(create.applicationInfo.engineName,XR_MAX_ENGINE_NAME_SIZE,"Blood Money VR D3D9 bridge");
        create.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);create.enabledExtensionCount=static_cast<unsigned>(enabled.size());create.enabledExtensionNames=enabled.data();
        if(!Check(api.CreateInstance(&create,&instance),"xrCreateInstance")||!api.ResolveInstance(instance))return false;
        for(const auto* extension:enabled)if(std::strcmp(extension,XR_OCULUS_AUDIO_DEVICE_GUID_EXTENSION_NAME)==0)
            api.GetInstanceProcAddr(instance,"xrGetAudioOutputDeviceGuidOculus",reinterpret_cast<PFN_xrVoidFunction*>(&getAudioOutput));
        XrInstanceProperties runtime{XR_TYPE_INSTANCE_PROPERTIES};if(!Check(api.GetInstanceProperties(instance,&runtime),"xrGetInstanceProperties"))return false;
        char text[250];std::snprintf(text,sizeof(text),"OpenXR active runtime: %.128s, version %llu.%llu.%llu.",runtime.runtimeName,
            static_cast<unsigned long long>(XR_VERSION_MAJOR(runtime.runtimeVersion)),static_cast<unsigned long long>(XR_VERSION_MINOR(runtime.runtimeVersion)),
            static_cast<unsigned long long>(XR_VERSION_PATCH(runtime.runtimeVersion)));Log(text);
        Log("OpenXR controller basis: grip position with aim orientation.");
        XrSystemGetInfo get{XR_TYPE_SYSTEM_GET_INFO};get.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        if(!Check(api.GetSystem(instance,&get,&system),"xrGetSystem(HMD)"))return false;
        count=0;if(!Check(api.EnumerateViewConfigurationViews(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr),"xrEnumerateViewConfigurationViews")||count!=2)
            return Failure(-92003,"The runtime must provide a two-eye PRIMARY_STEREO view configuration.");
        if(!Check(api.EnumerateViewConfigurationViews(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&count,recommendation),"xrEnumerateViewConfigurationViews"))return false;
        count=0;if(!Check(api.EnumerateEnvironmentBlendModes(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr),"xrEnumerateEnvironmentBlendModes"))return false;
        std::vector<XrEnvironmentBlendMode> blends(count);if(!Check(api.EnumerateEnvironmentBlendModes(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,count,&count,blends.data()),"xrEnumerateEnvironmentBlendModes"))return false;
        if(std::find(blends.begin(),blends.end(),XR_ENVIRONMENT_BLEND_MODE_OPAQUE)==blends.end())return Failure(-92003,"An opaque HMD blend mode is required for this game.");
        XrGraphicsRequirementsD3D11KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        if(!Check(api.GetD3D11GraphicsRequirementsKHR(instance,system,&requirements),"xrGetD3D11GraphicsRequirementsKHR"))return false;
        IDXGIFactory1* factory=nullptr;if(!Hr(CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory)),"CreateDXGIFactory1"))return false;
        IDXGIAdapter1* selected=nullptr;for(unsigned i=0;;++i){IDXGIAdapter1* adapter=nullptr;if(factory->EnumAdapters1(i,&adapter)==DXGI_ERROR_NOT_FOUND)break;if(!adapter)break;
            DXGI_ADAPTER_DESC1 description{};if(SUCCEEDED(adapter->GetDesc1(&description))&&std::memcmp(&description.AdapterLuid,&requirements.adapterLuid,sizeof(LUID))==0){selected=adapter;break;}adapter->Release();}
        factory->Release();if(!selected)return Failure(-92002,"The headset's OpenXR graphics adapter LUID is unavailable.");
        const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
        std::vector<D3D_FEATURE_LEVEL> acceptable;for(auto l:levels)if(l>=requirements.minFeatureLevel)acceptable.push_back(l);
        D3D_FEATURE_LEVEL level{};const auto hr=acceptable.empty()?E_FAIL:D3D11CreateDevice(selected,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            acceptable.data(),static_cast<unsigned>(acceptable.size()),D3D11_SDK_VERSION,&device,&level,&context);selected->Release();
        if(!Hr(hr,"D3D11CreateDevice on the OpenXR adapter"))return false;
        if(probe){Log("OpenXR runtime/HMD/adapter probe passed; no session created and runtime selection unchanged.");return true;}
        XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};binding.device=device;
        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};sessionInfo.next=&binding;sessionInfo.systemId=system;
        if(!Check(api.CreateSession(instance,&sessionInfo,&session),"xrCreateSession"))return false;
        if(!CreateSpaces(outputDirectory+L"vr.ini"))return false;
        if(!CreateActions())return false;
        count=0;if(!Check(api.EnumerateSwapchainFormats(session,0,&count,nullptr),"xrEnumerateSwapchainFormats"))return false;
        std::vector<std::int64_t> formats(count);if(!Check(api.EnumerateSwapchainFormats(session,count,&count,formats.data()),"xrEnumerateSwapchainFormats"))return false;
        format=SelectSwapchainFormat(formats);
        if(!format)return Failure(-92003,"The OpenXR runtime offers no supported 8-bit BGRA/RGBA swapchain format.");
        rgba=format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||format==DXGI_FORMAT_R8G8B8A8_UNORM;
        char selectedFormat[200];std::snprintf(selectedFormat,sizeof(selectedFormat),"OpenXR swapchain format: %lld, sRGB=%s, channel conversion=%s.",
            static_cast<long long>(format),SrgbFormat(format)?"yes":"no",rgba?"BGRA to RGBA":"none");Log(selectedFormat);
        error=0;std::snprintf(errorText,sizeof(errorText),"OpenXR initialized; waiting for READY and tracked views.");return true;
    }

    bool CreateSpaces(const std::wstring& ini){
        unsigned count=0;if(!Check(api.EnumerateReferenceSpaces(session,0,&count,nullptr),"xrEnumerateReferenceSpaces"))return false;
        std::vector<XrReferenceSpaceType> spaces(count);if(!Check(api.EnumerateReferenceSpaces(session,count,&count,spaces.data()),"xrEnumerateReferenceSpaces"))return false;
        XrReferenceSpaceCreateInfo reference{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};reference.poseInReferenceSpace=OpenXRPolicy::Identity();
        reference.referenceSpaceType=std::find(spaces.begin(),spaces.end(),XR_REFERENCE_SPACE_TYPE_STAGE)!=spaces.end()?XR_REFERENCE_SPACE_TYPE_STAGE:XR_REFERENCE_SPACE_TYPE_LOCAL;
        Log(reference.referenceSpaceType==XR_REFERENCE_SPACE_TYPE_STAGE?"OpenXR tracking origin: STAGE (floor).":"OpenXR tracking origin: LOCAL (runtime has no STAGE).");
        localFloorOffset=0;
        if(reference.referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL){
            const unsigned millimeters=GetPrivateProfileIntW(L"VR",L"OpenXRLocalFloorMillimeters",1700,ini.c_str());
            localFloorOffset=std::min(2500u,millimeters)/1000.f;
            // Move the reference origin down, so every head/eye/hand pose is
            // consistently floor-relative; never add height to only the head.
            reference.poseInReferenceSpace.position.y=-localFloorOffset;
        }
        if(!Check(api.CreateReferenceSpace(session,&reference,&world),"xrCreateReferenceSpace(world)"))return false;
        worldReference=reference;
        // VIEW is head-relative. A LOCAL world floor correction must never
        // leak into the head space or the head-locked menu panel.
        reference.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;reference.poseInReferenceSpace=OpenXRPolicy::Identity();
        return Check(api.CreateReferenceSpace(session,&reference,&view),"xrCreateReferenceSpace(VIEW)");
    }
    bool Path(const char* text,XrPath& path){return Check(api.StringToPath(instance,text,&path),"xrStringToPath");}
    bool CreateAction(const char* name,XrActionType type,XrAction& handle){
        XrActionCreateInfo create{XR_TYPE_ACTION_CREATE_INFO};create.actionType=type;create.countSubactionPaths=2;create.subactionPaths=actions.hand;
        std::snprintf(create.actionName,sizeof(create.actionName),"%s",name);std::snprintf(create.localizedActionName,sizeof(create.localizedActionName),"%s",name);
        return Check(api.CreateAction(actions.set,&create,&handle),"xrCreateAction");
    }
    bool Suggest(const char* profile,const char* grip,const char* gripButton,const char* stick,const char* primaryLeft,const char* secondaryLeft,
            const char* primaryRight,const char* secondaryRight,const char* stickClick,const char* menu){
        XrPath profilePath{};if(!Path(profile,profilePath))return false;std::vector<XrActionSuggestedBinding> bindings;
        auto bind=[&](XrAction action,unsigned hand,const char* suffix){if(!suffix)return true;
            const std::string path=std::string(hand?"/user/hand/right":"/user/hand/left")+suffix;XrPath p{};if(!Path(path.c_str(),p))return false;bindings.push_back({action,p});return true;};
        for(unsigned h=0;h<2;++h)if(!bind(actions.pose,h,"/input/grip/pose")||!bind(actions.aimPose,h,"/input/aim/pose")||!bind(actions.trigger,h,"/input/trigger/value")||
            !bind(actions.grip,h,grip)||!bind(actions.gripClick,h,gripButton)||!bind(actions.stick,h,stick)||
            !bind(actions.primary,h,h?primaryRight:primaryLeft)||!bind(actions.secondary,h,h?secondaryRight:secondaryLeft)||
            !bind(actions.click,h,stickClick)||(!h&&!bind(actions.menu,h,menu)))return false;
        XrInteractionProfileSuggestedBinding suggestion{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};suggestion.interactionProfile=profilePath;
        suggestion.countSuggestedBindings=static_cast<unsigned>(bindings.size());suggestion.suggestedBindings=bindings.data();
        const auto result=api.SuggestInteractionProfileBindings(instance,&suggestion);
        // A runtime can reject profiles outside its supported hardware. That is
        // expected; never discard bindings already accepted for another profile.
        if(XR_FAILED(result)){char text[250];std::snprintf(text,sizeof(text),"OpenXR profile unavailable: %s (%d).",profile,static_cast<int>(result));Log(text);}
        return XR_SUCCEEDED(result);
    }
    bool CreateActions(){
        if(!Path("/user/hand/left",actions.hand[0])||!Path("/user/hand/right",actions.hand[1]))return false;
        XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};std::strcpy(set.actionSetName,"blood_money");std::strcpy(set.localizedActionSetName,"Blood Money VR");
        if(!Check(api.CreateActionSet(instance,&set,&actions.set),"xrCreateActionSet"))return false;
        if(!CreateAction("hand_pose",XR_ACTION_TYPE_POSE_INPUT,actions.pose)||!CreateAction("hand_aim_pose",XR_ACTION_TYPE_POSE_INPUT,actions.aimPose)||!CreateAction("trigger",XR_ACTION_TYPE_FLOAT_INPUT,actions.trigger)||
            !CreateAction("grip",XR_ACTION_TYPE_FLOAT_INPUT,actions.grip)||!CreateAction("grip_click",XR_ACTION_TYPE_BOOLEAN_INPUT,actions.gripClick)||
            !CreateAction("stick",XR_ACTION_TYPE_VECTOR2F_INPUT,actions.stick)||!CreateAction("primary",XR_ACTION_TYPE_BOOLEAN_INPUT,actions.primary)||
            !CreateAction("secondary",XR_ACTION_TYPE_BOOLEAN_INPUT,actions.secondary)||!CreateAction("stick_click",XR_ACTION_TYPE_BOOLEAN_INPUT,actions.click)||
            !CreateAction("menu",XR_ACTION_TYPE_BOOLEAN_INPUT,actions.menu))return false;
        unsigned accepted=0;
        accepted+=Suggest("/interaction_profiles/oculus/touch_controller","/input/squeeze/value",nullptr,"/input/thumbstick","/input/x/click","/input/y/click","/input/a/click","/input/b/click","/input/thumbstick/click","/input/menu/click");
        accepted+=Suggest("/interaction_profiles/valve/index_controller","/input/squeeze/value",nullptr,"/input/thumbstick","/input/a/click","/input/b/click","/input/a/click","/input/b/click","/input/thumbstick/click",nullptr);
        accepted+=Suggest("/interaction_profiles/htc/vive_controller",nullptr,"/input/squeeze/click","/input/trackpad","/input/trackpad/click","/input/menu/click","/input/trackpad/click","/input/menu/click",nullptr,nullptr);
        accepted+=Suggest("/interaction_profiles/microsoft/motion_controller",nullptr,"/input/squeeze/click","/input/thumbstick","/input/trackpad/click","/input/menu/click","/input/trackpad/click","/input/menu/click","/input/thumbstick/click",nullptr);
        // HP's profile is an extension on older runtimes, so retain Microsoft
        // bindings even if this optional newer profile is unavailable.
        accepted+=Suggest("/interaction_profiles/hp/mixed_reality_controller","/input/squeeze/value",nullptr,"/input/thumbstick","/input/x/click","/input/y/click","/input/a/click","/input/b/click","/input/thumbstick/click","/input/menu/click");
        if(!accepted)return Failure(-92004,"The runtime accepted no supported controller interaction profile.");
        for(unsigned h=0;h<2;++h){XrActionSpaceCreateInfo space{XR_TYPE_ACTION_SPACE_CREATE_INFO};space.action=actions.pose;space.subactionPath=actions.hand[h];space.poseInActionSpace=OpenXRPolicy::Identity();
            if(!Check(api.CreateActionSpace(session,&space,&actions.spaces[h]),"xrCreateActionSpace(grip)"))return false;
            space.action=actions.aimPose;
            if(!Check(api.CreateActionSpace(session,&space,&actions.aimSpaces[h]),"xrCreateActionSpace(aim)"))return false;}
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};attach.countActionSets=1;attach.actionSets=&actions.set;
        return Check(api.AttachSessionActionSets(session,&attach),"xrAttachSessionActionSets");
    }
    bool Events(){
        for(;;){XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};const auto result=api.PollEvent(instance,&event);
            if(result==XR_EVENT_UNAVAILABLE)return true;if(!Check(result,"xrPollEvent"))return false;
            if(event.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING){quit=true;return true;}
            if(event.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED){
                const auto& change=*reinterpret_cast<const XrEventDataSessionStateChanged*>(&event);if(change.session!=session)continue;state=change.state;
                char text[100];std::snprintf(text,sizeof(text),"OpenXR session state: %d.",static_cast<int>(state));Log(text);
                if(state==XR_SESSION_STATE_READY&&!running){XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};begin.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    if(!Check(api.BeginSession(session,&begin),"xrBeginSession"))return false;running=true;}
                if(state==XR_SESSION_STATE_STOPPING&&running){if(!Check(api.EndSession(session),"xrEndSession"))return false;running=false;configured=false;submitted=0;layer=Layer::None;lastWorldHeadTime=0;++originEpoch;}
                if(state==XR_SESSION_STATE_EXITING||state==XR_SESSION_STATE_LOSS_PENDING){quit=true;running=false;}
            }
            if(event.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING){
                const auto& change=*reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(&event);
                if(change.session!=session||change.referenceSpaceType!=worldReference.referenceSpaceType)continue;
                if(!everConfigured){
                    // No game poses have been published in this origin yet.
                    earliestCalibrationTime=std::max(earliestCalibrationTime,change.changeTime);continue;
                }
                const auto at=std::upper_bound(referenceChanges.begin(),referenceChanges.end(),change.changeTime,
                    [](XrTime time,const auto& pending){return time<pending.changeTime;});
                referenceChanges.insert(at,change);
            }
        }
    }
    bool RelateOrigin(XrTime boundary,XrPosef& offset)const {
        constexpr XrTime recent=100000000; // 100 ms in OpenXR time.
        if(!api.LocateSpace||!lastWorldHeadTime||boundary<=lastWorldHeadTime||
           boundary-lastWorldHeadTime>recent||displayTime-boundary>recent)return false;
        constexpr auto valid=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
        XrSpaceLocation before{XR_TYPE_SPACE_LOCATION},after{XR_TYPE_SPACE_LOCATION};
        return XR_SUCCEEDED(api.LocateSpace(view,world,boundary-1,&before))&&
            XR_SUCCEEDED(api.LocateSpace(view,world,boundary,&after))&&
            (before.locationFlags&valid)==valid&&(after.locationFlags&valid)==valid&&
            OpenXRPolicy::NearbyHead(lastWorldHead,before.pose)&&
            OpenXRPolicy::RebaseFromHead(worldReference.poseInReferenceSpace,before.pose,after.pose,offset);
    }
    bool ApplyReferenceChanges(){
        for(const auto& change:referenceChanges){
            if(displayTime<change.changeTime)break;
            XrSpace replacement=XR_NULL_HANDLE;
            auto reference=worldReference;
            const bool supplied=change.poseValid&&OpenXRPolicy::ValidPose(change.poseInPreviousSpace);
            if(supplied){
                // The runtime reports its natural origin, without our floor
                // offset. Keep all cached game poses in the same world frame.
                reference.poseInReferenceSpace=OpenXRPolicy::RebaseOffset(worldReference.poseInReferenceSpace,change.poseInPreviousSpace);
            }
            if((supplied||RelateOrigin(change.changeTime,reference.poseInReferenceSpace))&&
               OpenXRPolicy::ValidPose(reference.poseInReferenceSpace)&&
               XR_FAILED(api.CreateReferenceSpace(session,&reference,&replacement)))replacement=XR_NULL_HANDLE;
            if(!replacement){
                // A new producer PID resets the game and controller origins
                // together when OpenXR cannot relate the two spaces.
                return Failure(VRIPC::kOpenXRRebaseRequired,"OpenXR did not supply a usable origin transform. Restarting VR output to renew tracking.");
            }
            if(projection.space==world)projection.space=replacement;
            if(quad.space==world)quad.space=replacement;
            api.DestroySpace(world);
            world=replacement;
            worldReference=reference;
            Log(supplied?"OpenXR reference space rebased from the runtime transform.":
                         "OpenXR reference space rebased from head poses at the origin change.");
        }
        referenceChanges.erase(referenceChanges.begin(),std::upper_bound(referenceChanges.begin(),referenceChanges.end(),displayTime,
            [](XrTime time,const auto& pending){return time<pending.changeTime;}));
        return true;
    }
    bool Begin(bool& shouldRender){
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};XrFrameState frame{XR_TYPE_FRAME_STATE};
        if(!Check(api.WaitFrame(session,&wait,&frame),"xrWaitFrame"))return false;
        // Every successful wait is matched with begin, including shouldRender=false.
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};if(!Check(api.BeginFrame(session,&begin),"xrBeginFrame"))return false;
        frameBegun=true;displayTime=frame.predictedDisplayTime;shouldRender=frame.shouldRender!=XR_FALSE;
        return referenceChanges.empty()||ApplyReferenceChanges();
    }
    bool End(const XrCompositionLayerBaseHeader* submittedLayer){
        if(!frameBegun)return false;XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};end.displayTime=displayTime;end.environmentBlendMode=blend;
        end.layerCount=submittedLayer?1:0;end.layers=submittedLayer?&submittedLayer:nullptr;
        const auto result=api.EndFrame(session,&end);frameBegun=false;if(!Check(result,"xrEndFrame"))return false;
        // Empty frame pacing is required by OpenXR, but proves no game image
        // reached the headset. Readiness must count actual composition layers.
        if(submittedLayer){++submitted;submitRate.Observe(GetTickCount());}
        return true;
    }
    bool Boolean(XrAction action,unsigned hand,bool* active=nullptr){XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};get.action=action;get.subactionPath=actions.hand[hand];
        XrActionStateBoolean value{XR_TYPE_ACTION_STATE_BOOLEAN};
        const bool available=XR_SUCCEEDED(api.GetActionStateBoolean(session,&get,&value))&&value.isActive;
        if(active)*active=available;
        return available&&value.currentState;}
    float Float(XrAction action,unsigned hand,bool* active=nullptr){XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};get.action=action;get.subactionPath=actions.hand[hand];
        XrActionStateFloat value{XR_TYPE_ACTION_STATE_FLOAT};
        const bool available=XR_SUCCEEDED(api.GetActionStateFloat(session,&get,&value))&&value.isActive&&std::isfinite(value.currentState);
        if(active)*active=available;
        return available?OpenXRPolicy::Unit(value.currentState):0;}
    void Sample(){
        tracking={};tracking.tick=GetTickCount();tracking.present=running&&state>=XR_SESSION_STATE_SYNCHRONIZED&&state<=XR_SESSION_STATE_FOCUSED;
        tracking.mounted=state==XR_SESSION_STATE_VISIBLE||state==XR_SESSION_STATE_FOCUSED;
        XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};if(XR_SUCCEEDED(api.LocateSpace(view,world,displayTime,&head)))
            OpenXRPolicy::ConvertPose(head,displayTime,tracking.tick,false,tracking.head);
        if(tracking.present&&tracking.head.orientationValid&&tracking.head.positionValid){
            lastWorldHead=head.pose;lastWorldHeadTime=displayTime;
        }
        XrActiveActionSet active{actions.set,XR_NULL_PATH};XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};sync.countActiveActionSets=1;sync.activeActionSets=&active;
        const auto result=api.SyncActions(session,&sync);const bool focused=result==XR_SUCCESS&&state==XR_SESSION_STATE_FOCUSED;
        for(unsigned h=0;h<2;++h){
            auto& hand=tracking.hands[h];XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};get.action=actions.pose;get.subactionPath=actions.hand[h];XrActionStatePose activePose{XR_TYPE_ACTION_STATE_POSE};
            if(result!=XR_SUCCESS)continue;
            XrSpaceLocation pose{XR_TYPE_SPACE_LOCATION},aim{XR_TYPE_SPACE_LOCATION};
            if(XR_SUCCEEDED(api.GetActionStatePose(session,&get,&activePose))&&activePose.isActive&&
               XR_SUCCEEDED(api.LocateSpace(actions.spaces[h],world,displayTime,&pose))){
                get.action=actions.aimPose;XrActionStatePose aimActive{XR_TYPE_ACTION_STATE_POSE};
                if(XR_SUCCEEDED(api.GetActionStatePose(session,&get,&aimActive))&&aimActive.isActive&&
                   XR_SUCCEEDED(api.LocateSpace(actions.aimSpaces[h],world,displayTime,&aim)))
                    OpenXRPolicy::ConvertControllerPose(pose,&aim,displayTime,tracking.tick,hand.pose);
            }
            if(!focused)continue;
            bool analogGrip=false,digitalGrip=false;
            const float grip=Float(actions.grip,h,&analogGrip);
            const bool clicked=Boolean(actions.gripClick,h,&digitalGrip);
            // Buttons come from the controller radio even when the cameras
            // lose the hand behind the headset. An inactive action is not up.
            hand.inputValid=analogGrip||digitalGrip;
            hand.trigger=Float(actions.trigger,h);hand.grip=std::max(grip,clicked?1.f:0.f);
            get.action=actions.stick;XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
            if(XR_SUCCEEDED(api.GetActionStateVector2f(session,&get,&stick))&&stick.isActive){hand.stick[0]=OpenXRPolicy::Axis(stick.currentState.x);hand.stick[1]=OpenXRPolicy::Axis(stick.currentState.y);}
            hand.buttons=OpenXRPolicy::ButtonMask(h,Boolean(actions.primary,h),Boolean(actions.secondary,h),Boolean(actions.click,h),Boolean(actions.menu,h));
        }
        if(!configured&&displayTime>=earliestCalibrationTime&&tracking.head.orientationValid&&tracking.head.positionValid){
            XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};locate.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;locate.displayTime=displayTime;locate.space=world;
            XrViewState viewState{XR_TYPE_VIEW_STATE};XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};std::uint32_t count=0;
            if(XR_SUCCEEDED(api.LocateViews(session,&locate,&viewState,2,&count,views))&&count==2&&
                (viewState.viewStateFlags&(XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT))==(XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT)){
                configured=OpenXRPolicy::ParallelEye(head.pose,views[0],eyeOffset[0],eyeFov[0])&&OpenXRPolicy::ParallelEye(head.pose,views[1],eyeOffset[1],eyeFov[1]);
                if(configured){everConfigured=true;Log("OpenXR per-eye IPD, parallel projection FOV and recommended dimensions calibrated from the runtime.");}
            }
        }
    }
    bool EnsureChains(unsigned width,unsigned height){
        if(chains[0].handle&&chains[1].handle&&chains[0].width==width&&chains[0].height==height)return true;
        if(width<16||height<16||width>VRIPC::kMaxWidth||height>VRIPC::kMaxHeight)return Failure(-92005,"Invalid captured frame dimensions.");
        CloseChains();
        for(auto& chain:chains){XrSwapchainCreateInfo create{XR_TYPE_SWAPCHAIN_CREATE_INFO};create.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            create.format=format;create.sampleCount=1;create.width=width;create.height=height;create.faceCount=1;create.arraySize=1;create.mipCount=1;
            if(!Check(api.CreateSwapchain(session,&create,&chain.handle),"xrCreateSwapchain"))return false;
            std::uint32_t count=0;if(!Check(api.EnumerateSwapchainImages(chain.handle,0,&count,nullptr),"xrEnumerateSwapchainImages")||!count||count>32)return false;
            chain.images.resize(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
            if(!Check(api.EnumerateSwapchainImages(chain.handle,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(chain.images.data())),"xrEnumerateSwapchainImages"))return false;
            chain.width=width;chain.height=height;
        }return true;
    }
    OpenXRUpload::Content UploadIdentity(const CapturedEye& captured,unsigned sourceEye)const {
        const auto& m=captured.policy.metadata;
        return {sourcePid,originEpoch,sourceEye,static_cast<std::uint32_t>(captured.sequence),m.frameId,m.tick,m.width,m.height,m.stride,captured.transportEpoch};
    }
    bool Upload(unsigned eye,const CapturedEye& captured,unsigned sourceEye){
        auto& chain=chains[eye];const auto identity=UploadIdentity(captured,sourceEye);
        // xrEndFrame uses the most recently released swapchain image. Do not
        // acquire another image just to skip its upload: it may contain older
        // pixels. Reuse the released image and still refresh layer pose/FOV.
        if(!chain.uploaded.NeedsUpload(identity,skipUnchangedUploads)){++skippedUploads;return true;}
        chain.uploaded.Invalidate();const auto start=std::chrono::steady_clock::now();
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};std::uint32_t index=0;
        if(!Check(api.AcquireSwapchainImage(chain.handle,&acquire,&index),"xrAcquireSwapchainImage"))return false;
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wait.timeout=1000000000;
        const auto waited=api.WaitSwapchainImage(chain.handle,&wait);
        if(waited!=XR_SUCCESS){Check(XR_FAILED(waited)?waited:XR_ERROR_RUNTIME_FAILURE,"xrWaitSwapchainImage");return false;}
        bool ok=index<chain.images.size()&&chain.images[index].texture;
        if(ok&&captured.gpuTexture){
            ok=!rgba;
            if(ok&&captured.gpuLease){
                chain.gpuTargets.resize(chain.images.size());auto& target=chain.gpuTargets[index];
                if(!target){auto next=std::make_shared<GPUFrame::UploadTarget>();if(next->Create(device,chain.images[index].texture))target=std::move(next);}
                ok=bool(target);
                if(ok){captured.gpuLease->Draw(target->rtv.p,captured.policy.metadata.width,captured.policy.metadata.height);
                    if(target->intermediate.p){context->CopyResource(chain.images[index].texture,target->intermediate.p);++gpuUploadFallbacks;}
                    else ++gpuDirectUploads;}
            }else if(ok)context->CopyResource(chain.images[index].texture,captured.gpuTexture.get());
            if(ok){context->Flush();ok=SUCCEEDED(device->GetDeviceRemovedReason());}
        }else if(ok){const unsigned char* pixels=captured.pixels.data();
            if(rgba||!SrgbFormat(format)){conversion=captured.pixels;const auto& linear=LinearRgb();
                for(std::size_t i=0;i+3<conversion.size();i+=4){
                    if(!SrgbFormat(format))for(unsigned c=0;c<3;++c)conversion[i+c]=linear[conversion[i+c]];
                    if(rgba)std::swap(conversion[i],conversion[i+2]);}
                pixels=conversion.data();}
            context->UpdateSubresource(chain.images[index].texture,0,nullptr,pixels,captured.policy.metadata.stride,0);context->Flush();
            ok=SUCCEEDED(device->GetDeviceRemovedReason());}
        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};const bool released=Check(api.ReleaseSwapchainImage(chain.handle,&release),"xrReleaseSwapchainImage");
        if(!ok)return Failure(-92002,"The OpenXR swapchain image index/texture is invalid, or the D3D11 device was removed.");
        if(released){chain.uploaded.Uploaded(identity);++uploadCalls;uploadedBytes+=static_cast<std::uint64_t>(captured.policy.metadata.stride)*captured.policy.metadata.height;
            if(captured.gpuTexture)++gpuUploads;else ++cpuUploads;
            const double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();uploadTotalMs+=elapsed;uploadMaxMs=std::max(uploadMaxMs,elapsed);}
        return released;
    }
    const XrCompositionLayerBaseHeader* Retained(){
        if(layer==Layer::Scene||layer==Layer::Scope)return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
        if(layer==Layer::Quad)return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);return nullptr;
    }
    bool Render(const OpenXRPolicy::Decision& decision,const CapturedEye (&eyes)[2]){
        if(decision.pendingScenePair){++deferredScenePairs;return true;}
        if(!decision.display)return true;
        const unsigned mono=decision.mono;const auto& selected=eyes[decision.scene?0:mono].policy.metadata;
        if(!EnsureChains(selected.width,selected.height))return false;
        if(decision.scene||decision.scope){
            for(unsigned eye=0;eye<2;++eye){const unsigned sourceEye=decision.scope?mono:eye;const auto& captured=eyes[sourceEye];if(!Upload(eye,captured,sourceEye))return false;
                auto& v=projectionViews[eye];v={XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};v.pose=OpenXRPolicy::RenderPose(captured.policy.metadata,eyeOffset[eye]);
                v.fov=decision.scope?OpenXRPolicy::ScopeFov(eyeFov):OpenXRPolicy::SourceFov(captured.policy.metadata.fov);
                v.subImage.swapchain=chains[eye].handle;v.subImage.imageRect=decision.scope?OpenXRPolicy::ScopeRect(selected.width,selected.height,v.fov):
                    XrRect2Di{{0,0},{static_cast<int>(selected.width),static_cast<int>(selected.height)}};
            }
            projection={XR_TYPE_COMPOSITION_LAYER_PROJECTION};projection.space=world;projection.viewCount=2;projection.views=projectionViews;
            layer=decision.scene?Layer::Scene:Layer::Scope;mode=decision.scene?"scene":"scope";
            if(decision.scene&&(lastSceneFrameId[0]!=eyes[0].policy.metadata.frameId||lastSceneFrameId[1]!=eyes[1].policy.metadata.frameId)){
                lastSceneFrameId[0]=eyes[0].policy.metadata.frameId;lastSceneFrameId[1]=eyes[1].policy.metadata.frameId;++sceneSourceUpdates;
                sceneRate.Observe(GetTickCount());
            }
        }else{
            if(!Upload(mono,eyes[mono],mono))return false;quad={XR_TYPE_COMPOSITION_LAYER_QUAD};quad.space=view;quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
            quad.subImage.swapchain=chains[mono].handle;quad.subImage.imageRect={{0,0},{static_cast<int>(selected.width),static_cast<int>(selected.height)}};
            quad.pose=OpenXRPolicy::Identity();quad.pose.position.z=-panelDistance;
            quad.size={panelWidth,panelWidth*selected.height/selected.width};
            // Optional contextual menus follow the same tracked left hand as
            // Meta; main menus/cutscenes remain readable, view-relative panels.
            if(decision.context&&contextAtHand&&tracking.head.positionValid&&tracking.hands[0].pose.positionValid){
                const auto& hand=tracking.hands[0].pose;const auto& head=tracking.head;
                const float dx=hand.position[0]-head.position[0],dy=hand.position[1]-head.position[1],dz=hand.position[2]-head.position[2];
                const float forward=-(dx*head.rotation[2]+dy*head.rotation[5]+dz*head.rotation[8]);
                if(dx*dx+dy*dy+dz*dz>.04f&&dx*dx+dy*dy+dz*dz<6.25f&&forward>.1f){
                    XrSpaceLocation headPose{XR_TYPE_SPACE_LOCATION};
                    if(XR_SUCCEEDED(api.LocateSpace(view,world,displayTime,&headPose))&&OpenXRPolicy::ValidPose(headPose.pose)){
                        quad.space=world;quad.size={contextWidth,contextWidth*selected.height/selected.width};quad.pose=headPose.pose;
                        const auto rise=OpenXRPolicy::Rotate(quad.pose.orientation,{0,.04f+quad.size.height*.5f,0});
                        quad.pose.position={hand.position[0]+rise.x,hand.position[1]+rise.y,hand.position[2]+rise.z};
                    }
                }
            }
            layer=Layer::Quad;mode=decision.context?"context":"ui";
        }return true;
    }
};

void Status(const OpenXRRenderer& renderer,const Source* source,const char* phase){
    std::wstring path,temporary;FILE* status=RuntimePaths::OpenStatus(outputDirectory,L"BloodMoneyOpenXR-status.json",path,temporary);if(!status)return;
    const auto now=GetTickCount();
    std::fprintf(status,"{\n\"backend\":\"openxr\",\"phase\":\"%s\",\"hostPid\":%lu,\"gamePid\":%lu,\"sessionState\":%d,\"updatedTick\":%lu,"
        "\"hostReady\":%s,\"visible\":%s,\"error\":%d,\"framesSubmitted\":%llu,\"renderMode\":\"%s\","
        "\"headTracked\":%s,\"leftTracked\":%s,\"rightTracked\":%s,\"leftInput\":%s,\"rightInput\":%s,"
        "\"controllerPoseBasis\":\"%s\",\"scenePairPolicy\":\"%s\",\"sceneSourceUpdates\":%llu,\"deferredScenePairs\":%llu,"
        "\"submitHz\":%.2f,\"sceneSourceHz\":%.2f,"
        "\"skipUnchangedUploads\":%s,\"textureUploadCalls\":%llu,\"textureUploadSkips\":%llu,\"textureUploadBytes\":%llu,"
        "\"textureUploadMeanMs\":%.3f,\"textureUploadMaxMs\":%.3f,\"textureUploadTotalMs\":%.3f,"
        "\"duplicateMonoReadSkips\":%llu,\"duplicateMonoReadBytesAvoided\":%llu,"
        "\"gpuTransportReason\":\"%s\",\"gpuTransportCopies\":%llu,\"gpuTransportBytesAvoided\":%llu,\"gpuTextureUploads\":%llu,\"cpuTextureUploads\":%llu,"
        "\"gpuDirectReads\":%llu,\"gpuDirectUploads\":%llu,\"gpuUploadFallbacks\":%llu,\"wgcPairsAccepted\":%llu,"
        "\"swapchainFormat\":%lld,\"swapchainSrgb\":%s,\"inputFocused\":%s,\"trigger\":[%.3f,%.3f],\"grip\":[%.3f,%.3f],"
        "\"sourceWidth\":%u,\"sourceHeight\":%u,\"recommendedEyeWidth\":[%u,%u],\"recommendedEyeHeight\":[%u,%u],\"localFloorOffsetMeters\":%.3f\n}\n",
        phase,GetCurrentProcessId(),source?source->pid:0,static_cast<int>(renderer.state),now,renderer.configured?"true":"false",
        renderer.state==XR_SESSION_STATE_VISIBLE||renderer.state==XR_SESSION_STATE_FOCUSED?"true":"false",renderer.error,
        static_cast<unsigned long long>(renderer.submitted),renderer.mode,renderer.tracking.head.orientationValid?"true":"false",
        renderer.tracking.hands[0].pose.positionValid?"true":"false",renderer.tracking.hands[1].pose.positionValid?"true":"false",
        renderer.tracking.hands[0].inputValid?"true":"false",renderer.tracking.hands[1].inputValid?"true":"false",
        "grip_position_aim_orientation",renderer.completedScenePairs?"completed_left_right":"latest_eyes",
        static_cast<unsigned long long>(renderer.sceneSourceUpdates),static_cast<unsigned long long>(renderer.deferredScenePairs),
        renderer.submitRate.Hz(now),renderer.sceneRate.Hz(now),
        renderer.skipUnchangedUploads?"true":"false",static_cast<unsigned long long>(renderer.uploadCalls),static_cast<unsigned long long>(renderer.skippedUploads),
        static_cast<unsigned long long>(renderer.uploadedBytes),renderer.uploadCalls?renderer.uploadTotalMs/renderer.uploadCalls:0,renderer.uploadMaxMs,renderer.uploadTotalMs,
        static_cast<unsigned long long>(renderer.duplicateMonoReads),static_cast<unsigned long long>(renderer.duplicateMonoBytes),
        renderer.gpuReason,static_cast<unsigned long long>(renderer.gpuCopies),static_cast<unsigned long long>(renderer.gpuBytesAvoided),static_cast<unsigned long long>(renderer.gpuUploads),static_cast<unsigned long long>(renderer.cpuUploads),
        static_cast<unsigned long long>(renderer.gpuDirectReads),static_cast<unsigned long long>(renderer.gpuDirectUploads),static_cast<unsigned long long>(renderer.gpuUploadFallbacks),static_cast<unsigned long long>(renderer.wgcPairs),
        static_cast<long long>(renderer.format),SrgbFormat(renderer.format)?"true":"false",renderer.state==XR_SESSION_STATE_FOCUSED?"true":"false",
        renderer.tracking.hands[0].trigger,renderer.tracking.hands[1].trigger,renderer.tracking.hands[0].grip,renderer.tracking.hands[1].grip,
        renderer.chains[0].width,renderer.chains[0].height,renderer.recommendation[0].recommendedImageRectWidth,renderer.recommendation[1].recommendedImageRectWidth,
        renderer.recommendation[0].recommendedImageRectHeight,renderer.recommendation[1].recommendedImageRectHeight,renderer.localFloorOffset);std::fclose(status);RuntimePaths::PublishStatus(temporary,path);
}
int Run(DWORD pid,unsigned seconds,bool probe){
    Source source;TrackingPublisher publisher;OpenXRRenderer renderer;
    const auto ini=outputDirectory+L"vr.ini";
    const bool useWgc=BloodMoneyWgc::Requested((outputDirectory+L"launcher.ini").c_str());
    BloodMoneyWgc::Consumer wgc;
    renderer.completedScenePairs=ScenePair::Enabled(ini,L"OpenXRCompletedScenePairs");
    if(!probe&&(!source.Open(pid)||!publisher.Open(pid))){
        renderer.Failure(-92006,"Cannot open compatible game capture/tracking IPC, or another tracking producer owns it.");
        if(source.compatible)InterlockedExchange(&source.shared->hostError,renderer.error);Status(renderer,&source,"source_unavailable");return 2;
    }
    if(!renderer.Initialize(probe)){
        if(source.shared)InterlockedExchange(&source.shared->hostError,renderer.error);
        Hands::TrackingFrame empty{};empty.tick=GetTickCount();publisher.Publish(empty,false,renderer.error,renderer.errorText);Status(renderer,probe?nullptr:&source,"initialization_failed");return 3;
    }
    if(probe){Status(renderer,nullptr,"probe_passed");return 0;}
    AudioHint::Writer audio;
    HostAudioEndpoint::Monitor<> defaultAudio;
    std::wstring runtimeEndpoint,windowsEndpoint;
    const bool audioOpened=audio.Open(pid,2);
    if(audioOpened){
        runtimeEndpoint=renderer.RuntimeAudioEndpoint();
        // Keep the optional OpenXR call on its owning thread. SteamVR and
        // other runtimes without a native hint use Windows discovery off-thread.
        if(runtimeEndpoint.empty())defaultAudio.Start();
        audio.Publish(runtimeEndpoint);
    }
    DWORD lastAudio=GetTickCount();
    Status(renderer,&source,"waiting_for_session_ready");
    renderer.contextAtHand=GetPrivateProfileIntW(L"VR",L"ContextMenuAtHand",0,ini.c_str())!=0;
    renderer.sourcePid=pid;renderer.skipUnchangedUploads=GetPrivateProfileIntW(L"VR",L"OpenXRSkipUnchangedUploads",1,ini.c_str())!=0;
    const bool directGPU=GetPrivateProfileIntW(L"VR",L"OpenXRDirectGPUUpload",0,ini.c_str())!=0;
    // The current shared GPU path preserves encoded RGB bytes. A runtime
    // offering only linear formats needs the CPU colour conversion below.
    GPUFrame::Consumer gpu;gpu.Open(pid,renderer.device,renderer.context,!renderer.rgba&&SrgbFormat(renderer.format),directGPU);renderer.gpuReason=gpu.reason;
    Log(directGPU?"OpenXR GPU images use fenced shared-slot leases and direct opaque uploads.":"OpenXR GPU images use intermediate private copies (baseline).");
    Log(renderer.skipUnchangedUploads?"OpenXR unchanged source images reuse the last released swapchain image.":"OpenXR unchanged source image reuse is disabled (baseline uploads).");
    Log(renderer.completedScenePairs?"OpenXR scene updates wait for complete left/right capture pairs on every runtime.":"OpenXR scene updates use the latest available eye images (baseline).");
    const auto start=GetTickCount();DWORD lastStatus=0,minimumTick=start;bool wasConfigured=false;CapturedEye eyes[2];std::uint64_t special=0;unsigned originEpoch=0;
    VRRecording::Capture recording(pid);
    while(source.Running()&&publisher.Owned()&&!Atomic(publisher.shared->shutdown)&&!renderer.quit&&(!seconds||GetTickCount()-start<seconds*1000)){
        if(audioOpened){
            const auto audioTick=GetTickCount();
            const bool defaultChanged=defaultAudio.ReadChanged(windowsEndpoint);
            if(audioTick-lastAudio>=2000){
                lastAudio=audioTick;
                runtimeEndpoint=renderer.RuntimeAudioEndpoint();
                if(runtimeEndpoint.empty())defaultAudio.Start();
                audio.Publish(runtimeEndpoint.empty()?windowsEndpoint:runtimeEndpoint);
            }else if(defaultChanged&&runtimeEndpoint.empty()){
                audio.Publish(windowsEndpoint);
            }
        }
        if(!renderer.Events())break;
        if(renderer.quit)break;
        if(originEpoch!=renderer.originEpoch){originEpoch=renderer.originEpoch;wasConfigured=false;eyes[0]={};eyes[1]={};special=0;minimumTick=GetTickCount();InterlockedExchange(&source.shared->hostReady,0);InterlockedExchange(&source.shared->hostSubmittedFrames,0);InterlockedExchange(&source.shared->hostVisible,0);}
        if(!renderer.running){
            const auto waitingTick=GetTickCount();InterlockedExchange(&source.shared->hostReady,0);InterlockedExchange(&source.shared->hostHeartbeatTick,waitingTick);
            recording.Tick(renderer.device,renderer.context,waitingTick,[](unsigned){return VRRecording::Eye{};});
            Hands::TrackingFrame empty{};empty.tick=waitingTick;publisher.Publish(empty,false,0,"Waiting for OpenXR session READY.");
            if(waitingTick-lastStatus>1000){Status(renderer,&source,"waiting_for_session_ready");lastStatus=waitingTick;}
            Sleep(10);continue;
        }
        bool shouldRender=false;if(!renderer.Begin(shouldRender))break;
        renderer.Sample();publisher.Publish(renderer.tracking,renderer.configured&&renderer.tracking.head.orientationValid,0,renderer.state==XR_SESSION_STATE_FOCUSED?"OpenXR session focused.":"OpenXR session not focused; controller inputs cleared.");
        if(renderer.configured&&!wasConfigured){
            std::memcpy(source.shared->eyeOffset,renderer.eyeOffset,sizeof(renderer.eyeOffset));std::memcpy(source.shared->eyeFov,renderer.eyeFov,sizeof(renderer.eyeFov));
            for(unsigned eye=0;eye<2;++eye){source.shared->recommendedWidth[eye]=renderer.recommendation[eye].recommendedImageRectWidth;source.shared->recommendedHeight[eye]=renderer.recommendation[eye].recommendedImageRectHeight;}
            MemoryBarrier();InterlockedExchange(&source.shared->hostReady,1);wasConfigured=true;minimumTick=GetTickCount();
        }else if(!renderer.configured&&wasConfigured){InterlockedExchange(&source.shared->hostReady,0);wasConfigured=false;eyes[0]={};eyes[1]={};special=0;minimumTick=GetTickCount();}
        const auto now=GetTickCount();
        InterlockedExchange(&source.shared->hostHeartbeatTick,now);InterlockedExchange(&source.shared->hostVisible,renderer.state==XR_SESSION_STATE_VISIBLE||renderer.state==XR_SESSION_STATE_FOCUSED);
        InterlockedExchange(&source.shared->hostHmdPresent,renderer.tracking.present);
        const LONG width=Atomic(source.shared->panelWidthMm),distance=Atomic(source.shared->panelDistanceMm);
        renderer.panelWidth=width>=800&&width<=8000?width/1000.f:3.6f;renderer.panelDistance=distance>=500&&distance<=6000?distance/1000.f:2.f;
        gpu.Tick();ReadEyes(*source.shared,eyes,minimumTick,renderer.duplicateMonoReads,renderer.duplicateMonoBytes,&gpu);
        if(useWgc&&!renderer.rgba&&SrgbFormat(renderer.format)){
            const DWORD minimum[2]{minimumTick,minimumTick};
            const VRIPC::EyeMetadata current[2]{eyes[0].policy.metadata,eyes[1].policy.metadata};
            ID3D11Texture2D* const keep[2]{eyes[0].gpuTexture.get(),eyes[1].gpuTexture.get()};
            VRIPC::EyeMetadata meta[2]{}; ID3D11Texture2D* textures[2]{};
            if(BloodMoneyWgc::ReadLatest(wgc,pid,renderer.device,renderer.context,minimum,current,keep,meta,textures)&&
               OpenXRPolicy::ValidMetadata(meta[0])&&OpenXRPolicy::ValidMetadata(meta[1])){
                for(unsigned side=0;side<2;++side){
                    auto& eye=eyes[side];eye.policy={true,meta[side]};eye.wgc=true;
                    eye.gpuTexture=HoldGPUImage(textures[side],{});eye.gpuLease.reset();eye.pixels.clear();
                }
                ++renderer.wgcPairs;
            }
        }
        renderer.gpuReason=eyes[0].wgc&&eyes[1].wgc?"wgc_active":gpu.reason;renderer.gpuCopies=gpu.copies+2*renderer.wgcPairs;renderer.gpuBytesAvoided=gpu.bytesAvoided;renderer.gpuDirectReads=gpu.directReads;
        OpenXRPolicy::Eye policy[2]={eyes[0].policy,eyes[1].policy};
        const bool paired=ScenePair::Required(renderer.completedScenePairs,policy[0].metadata.frameId,policy[1].metadata.frameId);
        const auto decision=OpenXRPolicy::Choose(policy,now,special,renderer.completedScenePairs,
            !paired||StableSceneRead(*source.shared,eyes));
        bool ok=true;if(shouldRender&&renderer.configured)ok=renderer.Render(decision,eyes);
        if(!renderer.End(ok&&shouldRender?renderer.Retained():nullptr))break;
        InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
        if(!ok)break;
        recording.Tick(renderer.device,renderer.context,now,[&](unsigned eye){
            return VRRecording::Eye{eyes[eye].policy.metadata,eyes[eye].gpuTexture.get(),eyes[eye].gpuLease.get()};
        });
        if(now-lastStatus>1000){Status(renderer,&source,"running");lastStatus=now;}
    }
    if(renderer.error)InterlockedExchange(&source.shared->hostError,renderer.error);
    InterlockedExchange(&source.shared->hostReady,0);InterlockedExchange(&source.shared->hostVisible,0);
    Status(renderer,&source,renderer.error?"stopped_error":"stopped");Log("OpenXR compositor host stopped.");return renderer.error?4:0;
}
} // namespace

int wmain(int argc,wchar_t** argv){
    DWORD pid=0;unsigned seconds=0;bool probe=false;
    wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))return 1;
    executableDirectory=executable;executableDirectory=executableDirectory.substr(0,executableDirectory.find_last_of(L"\\/")+1);outputDirectory=executableDirectory;
    for(int i=1;i<argc;++i){
        if((std::wcscmp(argv[i],L"--pid")==0||std::wcscmp(argv[i],L"--game")==0)&&i+1<argc)pid=std::wcstoul(argv[++i],nullptr,10);
        else if(std::wcscmp(argv[i],L"--seconds")==0&&i+1<argc)seconds=std::min(300u,static_cast<unsigned>(std::wcstoul(argv[++i],nullptr,10)));
        else if(std::wcscmp(argv[i],L"--output")==0&&i+1<argc){outputDirectory=argv[++i];if(!outputDirectory.empty()&&outputDirectory.back()!=L'\\'&&outputDirectory.back()!=L'/')outputDirectory+=L'\\';}
        else if(std::wcscmp(argv[i],L"--probe")==0||std::wcscmp(argv[i],L"--check")==0)probe=true;
        else {std::fprintf(stderr,"Usage: OpenXRVRHost.exe --pid GAME_PID [--seconds N] [--output DIRECTORY] | --check\n");return 1;}
    }
    if(!pid&&!probe)return 1;
    logFile=RuntimePaths::OpenLog(RuntimePaths::File(outputDirectory,L"BloodMoneyOpenXR.log"));Log("Blood Money OpenXR D3D11 compositor host (x64).");
    const int result=Run(pid,seconds,probe);if(logFile)std::fclose(logFile);logFile=nullptr;return result;
}
