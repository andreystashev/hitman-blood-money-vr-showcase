#include "runtime_paths.hpp"
#include "mono_frame_read.hpp"
#include "meta_runtime.hpp"
#include "audio_hint.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#define OVR_CAPI_NO_UTILS
#include <OVR_CAPI.h>
#include <OVR_CAPI_D3D.h>
#include "vr_ipc.hpp"
#include "frame_metrics.hpp"
#include "cpu_timer.hpp"
#include "scene_pair.hpp"
#include "gpu_frame_consumer.hpp"
#include "vr_recording.hpp"

static_assert(sizeof(void*)==8,"The Meta compositor host must be compiled for x64.");
static_assert(sizeof(ovrTrackingState)==312,"Unexpected LibOVR tracking ABI.");
static_assert(sizeof(ovrEyeRenderDesc)==56,"Unexpected LibOVR legacy eye-render ABI.");

#include "wgc_frame_consumer.hpp"

namespace {
constexpr int kRuntimeMissing=-91001,kExportMissing=-91002,kGraphicsFailed=-91003;
constexpr int kBadFrame=-91004,kSourceMissing=-91005,kSourceProtocol=-91006;
FILE* logFile=nullptr;
std::wstring outputDirectory;

void Log(const char* message) {
    std::printf("%s\n",message);std::fflush(stdout);
    if(logFile){RuntimePaths::Print(logFile,"[%lu] %s\n",GetTickCount(),message);}
}

template<class T> void Release(T*& resource) {
    if(resource){resource->Release();resource=nullptr;}
}
template<class T> bool Resolve(HMODULE module,const char* name,T& function) {
    function=reinterpret_cast<T>(GetProcAddress(module,name));return function!=nullptr;
}

bool FinitePose(const ovrPosef& pose) {
    const auto& q=pose.Orientation;const auto& p=pose.Position;
    const float length=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    return std::isfinite(length)&&length>0.9f&&length<1.1f&&
        std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
}

ovrVector3f Rotate(const ovrQuatf& q,const ovrVector3f& value) {
    // Rotate without changing the convention of the camera's Oculus pose.
    const ovrVector3f twiceCross{2*(q.y*value.z-q.z*value.y),
        2*(q.z*value.x-q.x*value.z),2*(q.x*value.y-q.y*value.x)};
    return {value.x+q.w*twiceCross.x+q.y*twiceCross.z-q.z*twiceCross.y,
        value.y+q.w*twiceCross.y+q.z*twiceCross.x-q.x*twiceCross.z,
        value.z+q.w*twiceCross.z+q.x*twiceCross.y-q.y*twiceCross.x};
}

struct ContextMenuConfig {
    bool atHand=false;
    float width=0.8f;
    // Explicit calibration only: never guess which corner contains the list.
    int left=0,top=0,right=1000,bottom=1000;
};

ovrRecti ContextViewport(unsigned width,unsigned height,const ContextMenuConfig& config) {
    ovrRecti full{{0,0},{static_cast<int>(width),static_cast<int>(height)}};
    if(!width||!height||config.left<0||config.left>1000||config.top<0||config.top>1000||
       config.right<0||config.right>1000||config.bottom<0||config.bottom>1000||
       config.right-config.left<10||config.bottom-config.top<10)return full;
    const int left=static_cast<int>(width*static_cast<unsigned>(config.left)/1000);
    const int top=static_cast<int>(height*static_cast<unsigned>(config.top)/1000);
    const int right=static_cast<int>((width*static_cast<unsigned>(config.right)+999)/1000);
    const int bottom=static_cast<int>((height*static_cast<unsigned>(config.bottom)+999)/1000);
    return {{left,top},{right-left,bottom-top}};
}

bool ContextPose(const ovrTrackingState& tracking,float panelHeight,ovrPosef& output) {
    constexpr unsigned tracked=ovrStatus_OrientationTracked|ovrStatus_PositionTracked;
    const auto& head=tracking.HeadPose.ThePose;
    const auto& hand=tracking.HandPoses[0].ThePose; // X/Y belong to the left controller.
    if((tracking.StatusFlags&tracked)!=tracked||(tracking.HandStatusFlags[0]&tracked)!=tracked||
       !FinitePose(head)||!FinitePose(hand)||!std::isfinite(panelHeight)||panelHeight<=0)return false;
    const float dx=hand.Position.x-head.Position.x,dy=hand.Position.y-head.Position.y,dz=hand.Position.z-head.Position.z;
    const float distanceSquared=dx*dx+dy*dy+dz*dz;
    if(distanceSquared<0.04f||distanceSquared>6.25f)return false;
    const auto forward=Rotate(head.Orientation,{0,0,-1});
    if(dx*forward.x+dy*forward.y+dz*forward.z<0.10f)return false;
    output=hand;
    // Tracking-space placement follows the controller. The panel faces the
    // current view, so rotating the wrist cannot turn the text upside down.
    output.Orientation=head.Orientation;
    const auto offset=Rotate(head.Orientation,{0,0.04f+panelHeight*0.5f,0});
    output.Position.x+=offset.x;output.Position.y+=offset.y;output.Position.z+=offset.z;
    return true;
}

class MetaRenderer {
public:
    HMODULE module=nullptr;
    std::wstring AudioEndpoint(){
        // Optional SDK entry point: older runtimes remain usable without it.
        using GetAudio=ovrResult(OVR_CDECL*)(wchar_t*);
        const auto get=module?reinterpret_cast<GetAudio>(GetProcAddress(module,"ovr_GetAudioDeviceOutGuidStr")):nullptr;
        wchar_t value[128]{};if(get&&OVR_SUCCESS(get(value))&&!value[127])return value;
        return {};
    }
    ovrSession session=nullptr;
    bool initialized=false;
    ovrHmdDesc hmd{};
    ovrEyeRenderDesc eyeDescription[2]{};
    ovrSizei recommendedSize[2]{};
    ovrTextureSwapChain chains[2]{};
    ID3D11Device* device=nullptr;
    ID3D11DeviceContext* context=nullptr;
    std::vector<ID3D11Texture2D*> textures[2];
    std::vector<std::shared_ptr<GPUFrame::UploadTarget>> gpuTargets[2];
    unsigned width=0,height=0;
    int error=0;
    char errorText[512]="Starting Meta compositor.";
    ovrResult lastSubmit=ovrSuccess;
    ovrSessionStatus previousStatus{};
    bool statusKnown=false;
    unsigned long long submitted=0;
    FrameMetrics::RateWindow submitRate;
    std::uint64_t uploadCalls=0,uploadTotalUs=0,submitTotalUs=0;
    const char* gpuReason="disabled";
    std::uint64_t gpuCopies=0,gpuBytesAvoided=0,gpuDirectReads=0;
    std::uint64_t gpuUploads=0,cpuUploads=0,gpuDirectUploads=0,gpuUploadFallbacks=0;
    ovrLayerEyeFov layer{};
    ovrLayerQuad quad{};
    float panelWidth=3.6f,panelDistance=2.0f;
    ContextMenuConfig contextMenu{};
    bool contextAnchored=false;
    const char* renderMode="waiting";
    unsigned lastMonoEye=0;
    DWORD lastMonoTick=0;
    bool lastMonoUi=false;
    bool lastMonoContext=false;
    double lastScopeSampleTime=0,lastSceneSampleTime=0;
    // Compositor-owned swapchain images outlive the source read cache. A
    // transport epoch reset invalidates reads, not the committed scene layer.
    bool committedScene=false;
    bool completedScenePairs=false,pendingScenePair=false;
    std::uint64_t deferredScenePairs=0,lastDeferredFrame=0,scenePairUpdates=0,mixedScenePairUpdates=0;
    std::uint64_t submittedSceneFrameId[2]{};
    DWORD submittedSceneTick[2]{};
    FrameMetrics::RateWindow scenePairRate;
    decltype(&ovr_Initialize) initialize=nullptr;
    decltype(&ovr_Shutdown) shutdown=nullptr;
    decltype(&ovr_Create) create=nullptr;
    decltype(&ovr_SetTrackingOriginType) setOrigin=nullptr;
    decltype(&ovr_Destroy) destroy=nullptr;
    decltype(&ovr_GetHmdDesc) getHmd=nullptr;
    decltype(&ovr_GetRenderDesc) getEye=nullptr;
    decltype(&ovr_GetFovTextureSize) getSize=nullptr;
    decltype(&ovr_GetTrackingState) getTracking=nullptr;
    decltype(&ovr_GetTimeInSeconds) getTime=nullptr;
    decltype(&ovr_GetPredictedDisplayTime) getDisplayTime=nullptr;
    decltype(&ovr_GetSessionStatus) getStatus=nullptr;
    decltype(&ovr_GetLastErrorInfo) lastError=nullptr;
    decltype(&ovr_CreateTextureSwapChainDX) createChain=nullptr;
    decltype(&ovr_GetTextureSwapChainLength) chainLength=nullptr;
    decltype(&ovr_GetTextureSwapChainCurrentIndex) chainIndex=nullptr;
    decltype(&ovr_GetTextureSwapChainBufferDX) chainBuffer=nullptr;
    decltype(&ovr_CommitTextureSwapChain) commitChain=nullptr;
    decltype(&ovr_DestroyTextureSwapChain) destroyChain=nullptr;
    decltype(&ovr_SubmitFrame) submit=nullptr;

    ~MetaRenderer(){Close();}
    void Error(int code,const char* text) {
        error=code;std::snprintf(errorText,sizeof(errorText),"%s",text);Log(errorText);
    }
    void ApiError(ovrResult result,const char* operation) {
        ovrErrorInfo info{};if(lastError)lastError(&info);
        char message[512];std::snprintf(message,sizeof(message),"%s failed (%d): %.420s",operation,result,info.ErrorString);
        Error(result,message);
    }
    bool Hr(HRESULT result,const char* operation) {
        if(SUCCEEDED(result))return true;
        char message[256];std::snprintf(message,sizeof(message),"%s failed (HRESULT 0x%08lx).",operation,static_cast<unsigned long>(result));
        Error(kGraphicsFailed,message);return false;
    }
    void CloseChains() {
        for(unsigned eye=0;eye<2;++eye){
            gpuTargets[eye].clear();
            for(auto& texture:textures[eye])Release(texture);
            textures[eye].clear();
            if(chains[eye]&&destroyChain&&session)destroyChain(session,chains[eye]);
            chains[eye]=nullptr;
        }
        width=height=0;layer={};quad={};committedScene=false;
    }
    void Close() {
        CloseChains();Release(context);Release(device);
        if(session&&destroy)destroy(session);session=nullptr;
        if(initialized&&shutdown)shutdown();initialized=false;
        if(module)FreeLibrary(module);module=nullptr;
    }
    bool Connect() {
        const auto runtime=MetaRuntime::Load();module=runtime.module;
        if(!module){Error(kRuntimeMissing,runtime.message.c_str());return false;}
        Log(runtime.message.c_str());
        const char* missing=nullptr;
#define GET(member,name) if(!missing&&!Resolve(module,name,member))missing=name
        GET(initialize,"ovr_Initialize");GET(shutdown,"ovr_Shutdown");
        GET(create,"ovr_Create");GET(destroy,"ovr_Destroy");
        GET(setOrigin,"ovr_SetTrackingOriginType");
        GET(getHmd,"ovr_GetHmdDesc");GET(getEye,"ovr_GetRenderDesc");
        GET(getSize,"ovr_GetFovTextureSize");GET(getTracking,"ovr_GetTrackingState");
        GET(getTime,"ovr_GetTimeInSeconds");GET(getDisplayTime,"ovr_GetPredictedDisplayTime");
        GET(getStatus,"ovr_GetSessionStatus");GET(lastError,"ovr_GetLastErrorInfo");
        GET(createChain,"ovr_CreateTextureSwapChainDX");
        GET(chainLength,"ovr_GetTextureSwapChainLength");
        GET(chainIndex,"ovr_GetTextureSwapChainCurrentIndex");
        GET(chainBuffer,"ovr_GetTextureSwapChainBufferDX");
        GET(commitChain,"ovr_CommitTextureSwapChain");
        GET(destroyChain,"ovr_DestroyTextureSwapChain");GET(submit,"ovr_SubmitFrame");
#undef GET
        if(missing){char message[160];std::snprintf(message,sizeof(message),"Meta runtime is missing export %s.",missing);Error(kExportMissing,message);return false;}
        ovrInitParams params{};params.Flags=ovrInit_RequestVersion;
        params.RequestedMinorVersion=OVR_MINOR_VERSION;params.ConnectionTimeoutMS=2000;
        ovrResult result=initialize(&params);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_Initialize");return false;}
        initialized=true;
        ovrGraphicsLuid luid{};result=create(&session,&luid);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_Create");return false;}
        result=setOrigin(session,ovrTrackingOrigin_FloorLevel);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_SetTrackingOriginType(FloorLevel)");return false;}
        hmd=getHmd(session);
        for(unsigned eye=0;eye<2;++eye){
            eyeDescription[eye]=getEye(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye]);
            recommendedSize[eye]=getSize(session,static_cast<ovrEyeType>(eye),hmd.DefaultEyeFov[eye],1.0f);
        }
        IDXGIFactory1* factory=nullptr;
        if(!Hr(CreateDXGIFactory1(__uuidof(IDXGIFactory1),reinterpret_cast<void**>(&factory)),"CreateDXGIFactory1"))return false;
        IDXGIAdapter1* selected=nullptr;
        for(unsigned index=0;;++index){
            IDXGIAdapter1* adapter=nullptr;
            if(factory->EnumAdapters1(index,&adapter)==DXGI_ERROR_NOT_FOUND)break;
            if(!adapter)break;
            DXGI_ADAPTER_DESC1 desc{};
            if(SUCCEEDED(adapter->GetDesc1(&desc))&&std::memcmp(&desc.AdapterLuid,luid.Reserved,sizeof(luid.Reserved))==0){selected=adapter;break;}
            adapter->Release();
        }
        factory->Release();
        if(!selected){Error(kGraphicsFailed,"Meta's graphics adapter LUID is unavailable. The host must use the headset's GPU.");return false;}
        D3D_FEATURE_LEVEL level{};
        HRESULT hr=D3D11CreateDevice(selected,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,0,D3D11_SDK_VERSION,&device,&level,&context);
        selected->Release();
        if(!Hr(hr,"D3D11CreateDevice on Meta adapter"))return false;
        char message[240];std::snprintf(message,sizeof(message),"Meta compositor connected: %.64s; IPD %.4f m; refresh %.1f Hz.",
            hmd.ProductName,eyeDescription[1].HmdToEyeOffset.x-eyeDescription[0].HmdToEyeOffset.x,hmd.DisplayRefreshRate);Log(message);
        for(unsigned eye=0;eye<2;++eye){
            const auto& f=eyeDescription[eye].Fov;
            std::snprintf(message,sizeof(message),"Eye %u FOV tangents L/R/U/D %.4f %.4f %.4f %.4f; recommended %d x %d.",
                eye,f.LeftTan,f.RightTan,f.UpTan,f.DownTan,recommendedSize[eye].w,recommendedSize[eye].h);Log(message);
        }
        error=0;std::snprintf(errorText,sizeof(errorText),"Meta compositor connected; waiting for game eye frames.");
        return true;
    }
    bool Status(ovrSessionStatus& out) {
        // The installed runtime may append status fields beyond SDK 1.10.
        struct Storage{ovrSessionStatus value;unsigned char extra[64];} storage{};
        ovrResult result=getStatus(session,&storage.value);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_GetSessionStatus");return false;}
        out=storage.value;
        if(!statusKnown||std::memcmp(&previousStatus,&out,sizeof(out))!=0){
            char message[200];std::snprintf(message,sizeof(message),"Meta session: visible=%d present=%d mounted=%d displayLost=%d shouldQuit=%d.",
                out.IsVisible,out.HmdPresent,out.HmdMounted,out.DisplayLost,out.ShouldQuit);Log(message);
            if(!out.IsVisible)Log("Headset output is not visible yet. Wear the HMD, close the Link desktop/Dash panel, and allow Unknown Sources in the PC Link app.");
            previousStatus=out;statusKnown=true;
        }
        return true;
    }
    bool EnsureChains(unsigned imageWidth,unsigned imageHeight) {
        if(width==imageWidth&&height==imageHeight&&chains[0]&&chains[1])return true;
        if(imageWidth<16||imageHeight<16||imageWidth>VRIPC::kMaxWidth||imageHeight>VRIPC::kMaxHeight){
            Error(kBadFrame,"Capture dimensions are outside the shared-frame limits.");return false;
        }
        CloseChains();
        for(unsigned eye=0;eye<2;++eye){
            ovrTextureSwapChainDesc desc{};
            desc.Type=ovrTexture_2D;desc.Format=OVR_FORMAT_B8G8R8A8_UNORM_SRGB;
            desc.ArraySize=1;desc.Width=static_cast<int>(imageWidth);desc.Height=static_cast<int>(imageHeight);
            desc.MipLevels=1;desc.SampleCount=1;desc.StaticImage=ovrFalse;
            desc.MiscFlags=ovrTextureMisc_DX_Typeless;desc.BindFlags=ovrTextureBind_DX_RenderTarget;
            ovrResult result=createChain(session,device,&desc,&chains[eye]);
            if(OVR_FAILURE(result)){ApiError(result,"ovr_CreateTextureSwapChainDX");return false;}
            int count=0;result=chainLength(session,chains[eye],&count);
            if(OVR_FAILURE(result)||count<1||count>16){ApiError(OVR_FAILURE(result)?result:ovrError_InvalidParameter,"ovr_GetTextureSwapChainLength");return false;}
            textures[eye].resize(static_cast<unsigned>(count),nullptr);
            for(int index=0;index<count;++index){
                result=chainBuffer(session,chains[eye],index,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&textures[eye][static_cast<unsigned>(index)]));
                if(OVR_FAILURE(result)){ApiError(result,"ovr_GetTextureSwapChainBufferDX");return false;}
            }
        }
        width=imageWidth;height=imageHeight;
        layer.Header.Type=ovrLayerType_EyeFov;layer.Header.Flags=ovrLayerFlag_HighQuality;
        for(unsigned eye=0;eye<2;++eye){layer.ColorTexture[eye]=chains[eye];layer.Viewport[eye].Size={static_cast<int>(width),static_cast<int>(height)};}
        char message[128];std::snprintf(message,sizeof(message),"Two native eye swapchains created: %u x %u BGRA sRGB.",width,height);Log(message);return true;
    }
    bool Upload(unsigned eye,const unsigned char* pixels,unsigned stride,const ovrPosef& renderPose,const ovrFovPort& fov,
        ID3D11Texture2D* gpuImage=nullptr,const std::shared_ptr<GPUFrame::ImageLease>& lease={}) {
        const auto uploadStart=FrameMetrics::Counter();
        int index=0;ovrResult result=chainIndex(session,chains[eye],&index);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_GetTextureSwapChainCurrentIndex");return false;}
        if(index<0||static_cast<unsigned>(index)>=textures[eye].size()){Error(kBadFrame,"Meta returned an invalid swapchain texture index.");return false;}
        auto* targetImage=textures[eye][static_cast<unsigned>(index)];
        if(gpuImage){
            if(lease){
                gpuTargets[eye].resize(textures[eye].size());auto& target=gpuTargets[eye][static_cast<unsigned>(index)];
                if(!target){auto next=std::make_shared<GPUFrame::UploadTarget>();
                    if(!next->Create(device,targetImage)){Error(kGraphicsFailed,"Cannot create a compatible GPU upload target for the Meta swapchain.");return false;}
                    target=std::move(next);}
                lease->Draw(target->rtv.p,width,height);
                if(target->intermediate.p){context->CopyResource(targetImage,target->intermediate.p);++gpuUploadFallbacks;}
                else ++gpuDirectUploads;
            }else context->CopyResource(targetImage,gpuImage);
            context->Flush();
            if(!Hr(device->GetDeviceRemovedReason(),"Meta GPU image upload"))return false;
        }else{
            if(!pixels){Error(kBadFrame,"Meta frame has neither CPU pixels nor a GPU image.");return false;}
            context->UpdateSubresource(targetImage,0,nullptr,pixels,stride,0);
        }
        result=commitChain(session,chains[eye]);
        if(OVR_FAILURE(result)){ApiError(result,"ovr_CommitTextureSwapChain");return false;}
        layer.RenderPose[eye]=renderPose;layer.Fov[eye]=fov;
        uploadTotalUs+=FrameMetrics::Microseconds(uploadStart);++uploadCalls;
        if(gpuImage)++gpuUploads;else ++cpuUploads;return true;
    }
    void SetRenderMode(const char* mode) {
        if(std::strcmp(mode,"scene")!=0&&std::strcmp(mode,"scene_hold")!=0)committedScene=false;
        if(std::strcmp(renderMode,mode)==0)return;
        renderMode=mode;
        char message[160];std::snprintf(message,sizeof(message),"Compositor render mode: %s.",mode);Log(message);
        if(std::strcmp(mode,"stale")==0)Log("Source frames stopped updating; showing the last image as a flat panel. Return focus to the game window.");
    }
    bool CanHoldScene()const {
        return committedScene&&(std::strcmp(renderMode,"scene")==0||std::strcmp(renderMode,"scene_hold")==0);
    }
    bool HoldScene(bool pendingPair=false){
        if(!CanHoldScene())return false;
        if(!pendingPair)SetRenderMode("scene_hold");
        return Submit(lastSceneSampleTime);
    }
    bool Submit(double sampleTime,bool flat=false,unsigned monoEye=0,bool contextFrame=false) {
        layer.SensorSampleTime=sampleTime;
        contextAnchored=false;
        if(flat){
            // A single compositor quad keeps menu text and the mouse cursor at
            // the same depth in both eyes. Never use per-eye headset FOVs for UI.
            quad.Header.Type=ovrLayerType_Quad;
            quad.Header.Flags=ovrLayerFlag_HighQuality|ovrLayerFlag_HeadLocked;
            quad.ColorTexture=chains[monoEye];
            quad.Viewport={};quad.Viewport.Size={static_cast<int>(width),static_cast<int>(height)};
            quad.QuadPoseCenter={};quad.QuadPoseCenter.Orientation.w=1;
            quad.QuadPoseCenter.Position.z=-panelDistance;
            quad.QuadSize={panelWidth,panelWidth*static_cast<float>(height)/static_cast<float>(width)};
            if(contextFrame&&contextMenu.atHand){
                const auto viewport=ContextViewport(width,height,contextMenu);
                const float aspect=static_cast<float>(viewport.Size.h)/viewport.Size.w;
                const float menuWidth=std::min(contextMenu.width,1.0f/aspect);
                ovrPosef pose{};
                const auto tracking=getTracking(session,getDisplayTime(session,static_cast<long long>(submitted+1)),ovrFalse);
                if(ContextPose(tracking,menuWidth*aspect,pose)){
                    quad.Header.Flags=ovrLayerFlag_HighQuality;
                    quad.Viewport=viewport;quad.QuadPoseCenter=pose;
                    quad.QuadSize={menuWidth,menuWidth*aspect};contextAnchored=true;
                }
                // Untracked/behind-head controller: retain the complete native
                // image at the normal head panel, including every menu choice.
            }
        }
        const ovrLayerHeader* layers[]={flat?&quad.Header:&layer.Header};
        // Quad dimensions are in metres; make its scale explicit rather than
        // relying on state left behind by a prior EyeFov submission.
        ovrViewScaleDesc scale{};scale.HmdSpaceToWorldScaleInMeters=1.0f;
        for(unsigned eye=0;eye<2;++eye)scale.HmdToEyeOffset[eye]=eyeDescription[eye].HmdToEyeOffset;
        const auto submitStart=FrameMetrics::Counter();
        lastSubmit=submit(session,static_cast<long long>(submitted+1),flat?&scale:nullptr,layers,1);
        if(OVR_FAILURE(lastSubmit)){ApiError(lastSubmit,"ovr_SubmitFrame");return false;}
        if(flat||std::strcmp(renderMode,"scope")==0)committedScene=false;
        else if(std::strcmp(renderMode,"scene")==0||std::strcmp(renderMode,"scene_hold")==0)committedScene=true;
        submitTotalUs+=FrameMetrics::Microseconds(submitStart);
        submitRate.Observe(GetTickCount());++submitted;return true;
    }
};

struct Source {
    HANDLE mapping=nullptr,process=nullptr;
    VRIPC::SharedFrames* shared=nullptr;
    DWORD pid=0;
    ~Source() {
        if(shared){InterlockedExchange(&shared->hostReady,0);UnmapViewOfFile(shared);}
        if(mapping)CloseHandle(mapping);if(process)CloseHandle(process);
    }
    bool Open(DWORD gamePid) {
        pid=gamePid;
        process=OpenProcess(SYNCHRONIZE,FALSE,pid);
        if(!process){Log("Cannot open the source game process.");return false;}
        wchar_t name[100];VRIPC::MappingName(name,100,pid);
        const DWORD deadline=GetTickCount()+5000;
        do {
            mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
            if(mapping)break;
            if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT)break;
            Sleep(50);
        }while(static_cast<LONG>(deadline-GetTickCount())>0);
        if(!mapping){Log("The game's VR capture mapping is absent. Enable capture with F9 first.");return false;}
        shared=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
        if(!shared){Log("Cannot map the game's VR frame buffers.");return false;}
        if(!VRIPC::Compatible(shared,pid)){
            InterlockedExchange(&shared->hostError,kSourceProtocol);
            Log("Game capture and VR host use incompatible IPC versions.");return false;
        }
        InterlockedExchange(&shared->hostReady,0);InterlockedExchange(&shared->hostError,0);
        InterlockedExchange(&shared->hostSubmittedFrames,0);return true;
    }
    bool Running() const {
        return shared&&InterlockedCompareExchange(&shared->captureEnabled,0,0)!=0&&
            InterlockedCompareExchange(&shared->shutdown,0,0)==0&&
            WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    void PublishConfiguration(const MetaRenderer& renderer) {
        for(unsigned eye=0;eye<2;++eye){
            const auto& offset=renderer.eyeDescription[eye].HmdToEyeOffset;
            const auto& fov=renderer.hmd.DefaultEyeFov[eye];
            shared->eyeOffset[eye][0]=offset.x;shared->eyeOffset[eye][1]=offset.y;shared->eyeOffset[eye][2]=offset.z;
            shared->eyeFov[eye][0]=fov.LeftTan;shared->eyeFov[eye][1]=fov.RightTan;
            shared->eyeFov[eye][2]=fov.UpTan;shared->eyeFov[eye][3]=fov.DownTan;
            shared->recommendedWidth[eye]=static_cast<unsigned>(renderer.recommendedSize[eye].w);
            shared->recommendedHeight[eye]=static_cast<unsigned>(renderer.recommendedSize[eye].h);
        }
        MemoryBarrier();InterlockedExchange(&shared->hostReady,1);
    }
};

struct CapturedEye {
    FrameMetrics::RateWindow sourceRate;
    std::uint64_t readCalls=0,readTotalUs=0,rejectedReads=0;
    LONG sequence=0;
    LONG duplicateSequence=0;
    std::uint64_t duplicateMonoReads=0,duplicateMonoBytes=0;
    bool omittedMono=false;
    VRIPC::EyeMetadata metadata{};
    std::vector<unsigned char> pixels;
    std::vector<unsigned char> readScratch;
    unsigned transportEpoch=0;
    std::shared_ptr<ID3D11Texture2D> gpuTexture;
    std::shared_ptr<GPUFrame::ImageLease> gpuLease;
    bool wgc=false;
    bool uploaded=false;
    LONG uploadedSequence=0;
    std::uint64_t uploadedFrameId=0;
    unsigned uploadedTransportEpoch=0;
    bool HasUploaded(const CapturedEye& source)const {
        // Left/right publication counters can coincide. The producer's frame
        // ID is global; duplicated mono slots deliberately share that ID.
        return uploaded&&source.metadata.frameId&&uploadedSequence==source.sequence&&
            uploadedFrameId==source.metadata.frameId&&uploadedTransportEpoch==source.transportEpoch;
    }
};

struct FrameDecision {
    bool scene=false,scope=false,context=false,canDisplay=false,pendingScenePair=false;
    unsigned monoEye=0;
    const char* mode="waiting";
};

bool CoherentSceneTicks(DWORD left,DWORD right,DWORD now) {
    return now-left<=250&&now-right<=250&&FrameMetrics::TickGap(left,right)<=100;
}

FrameDecision ChooseFrames(const CapturedEye (&eyes)[2],DWORD now,std::uint64_t& lastSpecialFrameId,bool completedScenePairs=false,bool stableSceneRead=true) {
    FrameDecision result;
    const bool available[2]={(eyes[0].sequence!=0||eyes[0].wgc)&&!eyes[0].omittedMono,
                             (eyes[1].sequence!=0||eyes[1].wgc)&&!eyes[1].omittedMono};
    const bool both=available[0]&&available[1];
    const bool context[2]={available[0]&&eyes[0].metadata.poseValid==VRIPC::kContextFrame,
        available[1]&&eyes[1].metadata.poseValid==VRIPC::kContextFrame};
    const bool ui[2]={available[0]&&(eyes[0].metadata.poseValid==VRIPC::kUiFrame||context[0]),
        available[1]&&(eyes[1].metadata.poseValid==VRIPC::kUiFrame||context[1])};
    const bool scope[2]={available[0]&&eyes[0].metadata.poseValid==VRIPC::kScopeFrame,
        available[1]&&eyes[1].metadata.poseValid==VRIPC::kScopeFrame};
    for(unsigned eye=0;eye<2;++eye)if(ui[eye]||scope[eye])
        lastSpecialFrameId=std::max(lastSpecialFrameId,eyes[eye].metadata.frameId);
    const bool dimensionsMatch=both&&eyes[0].metadata.width==eyes[1].metadata.width&&
        eyes[0].metadata.height==eyes[1].metadata.height;
    const bool fresh[2]={available[0]&&now-eyes[0].metadata.tick<=1000,
        available[1]&&now-eyes[1].metadata.tick<=1000};
    // Alternating eyes normally differ by one game frame. Do not compose a
    // moving scene with an eye captured hundreds of milliseconds earlier.
    // The compositor retains its committed stereo layer during a capture stall.
    const bool coherent=both&&CoherentSceneTicks(eyes[0].metadata.tick,eyes[1].metadata.tick,now);
    // Neither a pre-menu nor a pre-scope eye can form the returning stereo pair,
    // even if the host missed that slot's intermediate monoscopic publication.
    result.scene=dimensionsMatch&&!ui[0]&&!ui[1]&&!scope[0]&&!scope[1]&&coherent&&
        eyes[0].metadata.frameId>lastSpecialFrameId&&eyes[1].metadata.frameId>lastSpecialFrameId;
    const auto left=eyes[0].metadata.frameId,right=eyes[1].metadata.frameId;
    result.pendingScenePair=result.scene&&ScenePair::Required(completedScenePairs,left,right)&&!ScenePair::Complete(left,right,stableSceneRead);
    if(result.pendingScenePair)result.scene=false;
    result.monoEye=available[0]?0:1;
    const bool special[2]={ui[0]||scope[0],ui[1]||scope[1]};
    if(special[0]||special[1]){
        result.monoEye=special[0]?0:1;
        // The game resolves paused/menu priority before tagging frames. Use the
        // latest tag here so an old UI slot cannot hold a newly entered scope,
        // or an old scope slot cover a newly opened pause menu.
        if(special[0]&&special[1]&&eyes[1].metadata.frameId>eyes[0].metadata.frameId)result.monoEye=1;
    }else if(both&&eyes[1].metadata.frameId>eyes[0].metadata.frameId)result.monoEye=1;
    result.scope=scope[result.monoEye]&&fresh[result.monoEye]&&
        eyes[result.monoEye].metadata.frameId==lastSpecialFrameId;
    result.context=context[result.monoEye]&&now-eyes[result.monoEye].metadata.tick<=250&&
        eyes[result.monoEye].metadata.frameId==lastSpecialFrameId;
    // Never replace a tracked scene by a head-locked quad just because the
    // other alternating eye is late. That changes view scale/position and
    // makes the entire weapon/body jump. Keep the last committed stereo pair.
    const bool canShowMono=special[0]||special[1];
    result.canDisplay=result.scene||result.scope||canShowMono;
    if(result.canDisplay)result.mode=result.scene?"scene":result.scope?"scope":result.context?"context":
        fresh[result.monoEye]&&ui[result.monoEye]?"ui":"stale";
    return result;
}

bool ValidMetadata(const VRIPC::EyeMetadata& metadata) {
    if(metadata.width<16||metadata.height<16||metadata.width>VRIPC::kMaxWidth||metadata.height>VRIPC::kMaxHeight||
        metadata.stride!=metadata.width*4||metadata.frameId==0)return false;
    // Tracked scene/scope or untracked mono UI/context list.
    // Menus remain usable even when no tracking pose is available yet.
    if(metadata.poseValid==VRIPC::kUiFrame||metadata.poseValid==VRIPC::kContextFrame)return true;
    if(metadata.poseValid!=VRIPC::kSceneFrame&&metadata.poseValid!=VRIPC::kScopeFrame)return false;
    for(float tangent:metadata.fov)if(!std::isfinite(tangent)||tangent<=0.01f||tangent>10.0f)return false;
    const ovrPosef pose{{metadata.headOrientation[0],metadata.headOrientation[1],metadata.headOrientation[2],metadata.headOrientation[3]},
        {metadata.headPosition[0],metadata.headPosition[1],metadata.headPosition[2]}};
    return FinitePose(pose)&&std::isfinite(metadata.sensorTime)&&metadata.sensorTime>=0;
}

bool ReadEye(const VRIPC::EyeFrame& shared,CapturedEye& eye,DWORD minimumTick,GPUFrame::Consumer* gpu=nullptr,unsigned eyeIndex=0,const CapturedEye* monoCache=nullptr) {
    auto* sequence=const_cast<volatile LONG*>(&shared.sequence);
    const LONG before=InterlockedCompareExchange(sequence,0,0);
    if(before==0||(before&1)!=0)return false;
    const auto epoch=shared.transportEpoch,transport=shared.transport,slot=shared.gpuSlot;
    if(before==eye.sequence&&epoch==eye.transportEpoch){eye.omittedMono=false;return false;}
    const auto readStart=FrameMetrics::Counter();
    VRIPC::EyeMetadata metadata{};std::memcpy(&metadata,&shared.metadata,sizeof(metadata));
    // A torn resize could otherwise combine the old stride with the new
    // height and read past all committed pixels before the final seqlock test.
    MemoryBarrier();if(InterlockedCompareExchange(sequence,0,0)!=before||shared.transport!=transport||shared.transportEpoch!=epoch)return false;
    if(!ValidMetadata(metadata)||static_cast<LONG>(metadata.tick-minimumTick)<0||
       (eye.wgc&&metadata.frameId<=eye.metadata.frameId))return false;
    if(transport==VRIPC::kGPU){
        ID3D11Texture2D* image=nullptr;std::shared_ptr<GPUFrame::ImageLease> lease;
        const bool mono=metadata.poseValid==VRIPC::kUiFrame||metadata.poseValid==VRIPC::kContextFrame||metadata.poseValid==VRIPC::kScopeFrame;
        // A missed left read can let the right cache acquire this exact mono
        // publication first. Reuse its lease: reclaiming a Reading slot would
        // fail forever while the old left cache pins the other left-ring slot.
        if(mono&&monoCache&&monoCache->gpuLease&&monoCache->gpuTexture&&
            monoCache->transportEpoch==epoch&&monoCache->gpuLease->slotIndex==slot&&
            std::memcmp(&monoCache->metadata,&metadata,sizeof(metadata))==0){
            lease=monoCache->gpuLease;image=monoCache->gpuTexture.get();
        }else if(!gpu||!gpu->Read(eyeIndex,slot,epoch,metadata,image,eye.gpuTexture.get(),&lease))return false;
        MemoryBarrier();if(InterlockedCompareExchange(sequence,0,0)!=before||shared.transportEpoch!=epoch)return false;
        if(lease)eye.gpuTexture={lease,image};
        else {image->AddRef();eye.gpuTexture={image,[](ID3D11Texture2D* p){p->Release();}};}
        eye.gpuLease=std::move(lease);eye.pixels.clear();eye.wgc=false;
        eye.sequence=before;eye.transportEpoch=epoch;eye.metadata=metadata;eye.omittedMono=false;
        eye.readTotalUs+=FrameMetrics::Microseconds(readStart);++eye.readCalls;eye.sourceRate.Observe(GetTickCount());return true;
    }
    if(transport!=VRIPC::kCPU)return false;
    const std::size_t bytes=static_cast<std::size_t>(metadata.stride)*metadata.height;
    try {eye.readScratch.resize(bytes);}catch(...){return false;}
    std::memcpy(eye.readScratch.data(),shared.pixels,bytes);
    MemoryBarrier();const LONG after=InterlockedCompareExchange(sequence,0,0);
    if(before!=after||(after&1)!=0||shared.transportEpoch!=epoch){++eye.rejectedReads;return false;}
    eye.pixels.swap(eye.readScratch);eye.gpuTexture.reset();eye.gpuLease.reset();eye.wgc=false;
    eye.sequence=after;eye.transportEpoch=epoch;eye.metadata=metadata;eye.omittedMono=false;
    eye.readTotalUs+=FrameMetrics::Microseconds(readStart);++eye.readCalls;
    eye.sourceRate.Observe(GetTickCount());return true;
}
void ReadEyes(const VRIPC::SharedFrames& shared,CapturedEye (&eyes)[2],DWORD minimumTick,bool (&changed)[2],GPUFrame::Consumer* gpu=nullptr){
    const auto epoch=shared.eyes[0].transportEpoch;
    if(eyes[0].transportEpoch!=epoch){eyes[0]={};eyes[1]={};eyes[0].transportEpoch=eyes[1].transportEpoch=epoch;}
    changed[0]=ReadEye(shared.eyes[0],eyes[0],minimumTick,gpu,0,&eyes[1]);changed[1]=false;
    if(const LONG duplicate=MonoFrameRead::Duplicate(shared.eyes[1],eyes[0].metadata,eyes[0].sequence!=0)){
        eyes[1].omittedMono=true;
        if(duplicate!=eyes[1].sequence&&duplicate!=eyes[1].duplicateSequence){
            ++eyes[1].duplicateMonoReads;
            eyes[1].duplicateMonoBytes+=std::uint64_t(eyes[0].metadata.stride)*eyes[0].metadata.height;
        }
        eyes[1].duplicateSequence=duplicate;
        // A previous right-only read of a mono image can own a LEFT-ring
        // slot. Keeping it while the new left image owns the other left slot
        // deadlocks publication. The compositor already owns its copied image;
        // release omitted GPU sources and force a real read if this eye returns.
        if(eyes[1].gpuTexture||eyes[1].gpuLease){
            eyes[1].gpuTexture.reset();eyes[1].gpuLease.reset();eyes[1].sequence=0;
        }
    }else changed[1]=ReadEye(shared.eyes[1],eyes[1],minimumTick,gpu,1);
    MemoryBarrier();for(unsigned eye=0;eye<2;++eye)
        if(shared.eyes[0].transportEpoch!=epoch||eyes[eye].transportEpoch!=epoch){eyes[eye].omittedMono=true;changed[eye]=false;}
    if(gpu)gpu->FlushShared9Reads();
}
bool StableSceneRead(const VRIPC::SharedFrames& shared,const CapturedEye (&eyes)[2]){
    if(eyes[0].wgc||eyes[1].wgc)return eyes[0].wgc&&eyes[1].wgc;
    // Each slot's seqlock alone is insufficient for the pair: while a slow
    // left read completes, the producer may publish L(n+1), then R(n+1).
    // Recheck both counters after both reads so cached L(n) cannot be accepted
    // with R(n+1), even though its IDs happen to satisfy left < right.
    const ScenePair::Publication publication[2]={{eyes[0].sequence,eyes[0].transportEpoch},{eyes[1].sequence,eyes[1].transportEpoch}};
    return ScenePair::Stable(shared,publication);
}

ovrPosef EyePose(const VRIPC::EyeMetadata& frame,const ovrVector3f& offset) {
    ovrPosef pose{{frame.headOrientation[0],frame.headOrientation[1],frame.headOrientation[2],frame.headOrientation[3]},
        {frame.headPosition[0],frame.headPosition[1],frame.headPosition[2]}};
    const auto rotated=Rotate(pose.Orientation,offset);
    pose.Position.x+=rotated.x;pose.Position.y+=rotated.y;pose.Position.z+=rotated.z;return pose;
}

ovrFovPort SymmetricScopeFov(const ovrFovPort (&nativeFov)[2]) {
    const float horizontal=std::max(std::max(nativeFov[0].LeftTan,nativeFov[0].RightTan),
        std::max(nativeFov[1].LeftTan,nativeFov[1].RightTan));
    const float vertical=std::max(std::max(nativeFov[0].UpTan,nativeFov[0].DownTan),
        std::max(nativeFov[1].UpTan,nativeFov[1].DownTan));
    // One original scope image must have the same optical centre in both eyes.
    // Copying it under the two asymmetric native eye FOVs would split the reticle.
    return {vertical,vertical,horizontal,horizontal};
}

ovrRecti ScopeViewport(unsigned width,unsigned height,const ovrFovPort& fov) {
    ovrRecti viewport{};
    viewport.Size={static_cast<int>(width),static_cast<int>(height)};
    if(!width||!height||!std::isfinite(fov.LeftTan)||!std::isfinite(fov.UpTan)||
       fov.LeftTan<=0||fov.UpTan<=0)return viewport;
    const double aspect=static_cast<double>(fov.LeftTan)/fov.UpTan;
    // Preserve pixel aspect in the full-view scope. Stretching a wide original
    // backbuffer across the nearly square headset FOV would turn a round optic
    // into an ellipse. Both eyes sample the same centred rectangle instead.
    if(static_cast<double>(width)/height>aspect){
        viewport.Size.w=std::max(1,std::min(static_cast<int>(width),
            static_cast<int>(std::round(height*aspect))));
    }else{
        viewport.Size.h=std::max(1,std::min(static_cast<int>(height),
            static_cast<int>(std::round(width/aspect))));
    }
    viewport.Pos.x=(static_cast<int>(width)-viewport.Size.w)/2;
    viewport.Pos.y=(static_cast<int>(height)-viewport.Size.h)/2;
    return viewport;
}

void WriteStatus(const MetaRenderer& renderer,const Source* source,const ovrSessionStatus& sessionStatus,
    const CapturedEye* eyes,const char* phase) {
    // Error strings are logged as text, so this small status file needs no JSON escaping.
    std::wstring path,temporary;FILE* status=RuntimePaths::OpenStatus(outputDirectory,L"BloodMoneyVR-status.json",path,temporary);
    if(!status)return;
    const DWORD now=GetTickCount();
    const unsigned ageLeft=eyes&&eyes[0].uploaded?now-eyes[0].metadata.tick:0;
    const unsigned ageRight=eyes&&eyes[1].uploaded?now-eyes[1].metadata.tick:0;
    const bool ready=source&&source->shared?InterlockedCompareExchange(&source->shared->hostReady,0,0)!=0:
        renderer.session&&renderer.device&&std::strstr(phase,"finished")==nullptr&&std::strstr(phase,"error")==nullptr;
    std::fprintf(status,"{\n  \"version\":\"0.11-render-preview\",\"hostPid\":%lu,\"gamePid\":%lu,\"phase\":\"%s\",\n"
        "  \"hostReady\":%s,\"hmdPresent\":%s,\"hmdMounted\":%s,\"visible\":%s,\n"
        "  \"framesSubmitted\":%llu,\"submitResult\":%d,\"error\":%d,\n"
        "  \"sourceWidth\":%u,\"sourceHeight\":%u,\"leftFrameAgeMs\":%u,\"rightFrameAgeMs\":%u,\"renderMode\":\"%s\",\n",
        GetCurrentProcessId(),source?source->pid:0,phase,ready?"true":"false",
        sessionStatus.HmdPresent?"true":"false",sessionStatus.HmdMounted?"true":"false",sessionStatus.IsVisible?"true":"false",
        renderer.submitted,renderer.lastSubmit,renderer.error,renderer.width,renderer.height,ageLeft,ageRight,renderer.renderMode);
    std::fprintf(status,"  \"recommendedEyeWidth\":[%d,%d],\"recommendedEyeHeight\":[%d,%d],"
        "\"transportMaxWidth\":%lu,\"transportMaxHeight\":%lu,\n",
        renderer.recommendedSize[0].w,renderer.recommendedSize[1].w,
        renderer.recommendedSize[0].h,renderer.recommendedSize[1].h,
        static_cast<unsigned long>(VRIPC::kMaxWidth),static_cast<unsigned long>(VRIPC::kMaxHeight));
    std::fprintf(status,"  \"completedScenePairs\":%s,\"pendingScenePair\":%s,\"deferredScenePairs\":%llu,"
        "\"scenePairUpdates\":%llu,\"mixedScenePairUpdates\":%llu,\"scenePairUpdateHz\":%.2f,"
        "\"submittedSceneFrameId\":[%llu,%llu],\"submittedSceneAgeMs\":[%lu,%lu],\n",
        renderer.completedScenePairs?"true":"false",renderer.pendingScenePair?"true":"false",
        static_cast<unsigned long long>(renderer.deferredScenePairs),static_cast<unsigned long long>(renderer.scenePairUpdates),
        static_cast<unsigned long long>(renderer.mixedScenePairUpdates),renderer.scenePairRate.Hz(now),
        static_cast<unsigned long long>(renderer.submittedSceneFrameId[0]),static_cast<unsigned long long>(renderer.submittedSceneFrameId[1]),
        static_cast<unsigned long>(renderer.scenePairUpdates?now-renderer.submittedSceneTick[0]:0),
        static_cast<unsigned long>(renderer.scenePairUpdates?now-renderer.submittedSceneTick[1]:0));
    const bool pair=eyes&&eyes[0].sequence&&eyes[1].sequence&&
        eyes[0].metadata.poseValid==VRIPC::kSceneFrame&&eyes[1].metadata.poseValid==VRIPC::kSceneFrame;
    const auto gap=pair?FrameMetrics::TickGap(eyes[0].metadata.tick,eyes[1].metadata.tick):0;
    const bool gpuActive=eyes&&((eyes[0].gpuTexture&&!eyes[0].omittedMono)||(eyes[1].gpuTexture&&!eyes[1].omittedMono));
    std::fprintf(status,"  \"transport\":\"%s\",\"runtimeRefreshHz\":%.2f,\"hostSubmitHz\":%.2f,\n"
        "  \"observedLeftHz\":%.2f,\"observedRightHz\":%.2f,\"stereoPairAvailable\":%s,\"stereoCaptureGapMs\":%u,\n"
        "  \"leftFrameId\":%llu,\"rightFrameId\":%llu,\"ipcReadCpuMeanMs\":%.3f,"
        "\"uploadCpuMeanMs\":%.3f,\"submitCpuMeanMs\":%.3f,\"ipcRejectedReads\":%llu,\n"
        "  \"duplicateMonoReadSkips\":%llu,\"duplicateMonoReadBytesAvoided\":%llu,\n"
        "  \"gpuTransportActive\":%s,\"gpuTransportReason\":\"%s\",\"gpuTransportCopies\":%llu,\"gpuTransportBytesAvoided\":%llu,"
        "\"gpuDirectReads\":%llu,\"gpuTextureUploads\":%llu,\"cpuTextureUploads\":%llu,\"gpuDirectUploads\":%llu,\"gpuUploadFallbacks\":%llu,\n"
        "  \"stereoPairCoherent\":%s,\"contextMenuAtHand\":%s,\"contextMenuAnchored\":%s\n}\n",
        gpuActive?"gpu_shared_textures":"cpu_shared_memory",renderer.hmd.DisplayRefreshRate,renderer.submitRate.Hz(now),
        eyes?eyes[0].sourceRate.Hz(now):0,eyes?eyes[1].sourceRate.Hz(now):0,pair?"true":"false",gap,
        static_cast<unsigned long long>(eyes?eyes[0].metadata.frameId:0),
        static_cast<unsigned long long>(eyes?eyes[1].metadata.frameId:0),
        eyes?(eyes[0].readTotalUs+eyes[1].readTotalUs)/(1000.0*std::max<std::uint64_t>(1,eyes[0].readCalls+eyes[1].readCalls)):0,
        renderer.uploadTotalUs/(1000.0*std::max<std::uint64_t>(1,renderer.uploadCalls)),
        renderer.submitTotalUs/(1000.0*std::max<unsigned long long>(1,renderer.submitted)),
        static_cast<unsigned long long>(eyes?eyes[0].rejectedReads+eyes[1].rejectedReads:0),
        static_cast<unsigned long long>(eyes?eyes[1].duplicateMonoReads:0),
        static_cast<unsigned long long>(eyes?eyes[1].duplicateMonoBytes:0),
        gpuActive?"true":"false",renderer.gpuReason,
        static_cast<unsigned long long>(renderer.gpuCopies),static_cast<unsigned long long>(renderer.gpuBytesAvoided),
        static_cast<unsigned long long>(renderer.gpuDirectReads),static_cast<unsigned long long>(renderer.gpuUploads),
        static_cast<unsigned long long>(renderer.cpuUploads),static_cast<unsigned long long>(renderer.gpuDirectUploads),
        static_cast<unsigned long long>(renderer.gpuUploadFallbacks),
        pair&&CoherentSceneTicks(eyes[0].metadata.tick,eyes[1].metadata.tick,now)?"true":"false",
        renderer.contextMenu.atHand?"true":"false",renderer.contextAnchored?"true":"false");
    std::fclose(status);RuntimePaths::PublishStatus(temporary,path);
}

int RunCapture(DWORD pid,unsigned seconds) {
    Source source;
    if(!source.Open(pid)){MetaRenderer unused;unused.error=kSourceMissing;WriteStatus(unused,&source,{},nullptr,"source_missing");return 2;}
    MetaRenderer renderer;
    const auto settingsPath=outputDirectory+L"vr.ini";
    const bool useWgc=BloodMoneyWgc::Requested((outputDirectory+L"launcher.ini").c_str());
    BloodMoneyWgc::Consumer wgc;std::uint64_t wgcPairs=0;
    renderer.completedScenePairs=ScenePair::Enabled(settingsPath,L"MetaCompletedScenePairs");
    renderer.contextMenu.atHand=GetPrivateProfileIntW(L"VR",L"ContextMenuAtHand",0,settingsPath.c_str())!=0;
    const unsigned contextWidth=GetPrivateProfileIntW(L"VR",L"ContextMenuWidthMm",800,settingsPath.c_str());
    renderer.contextMenu.width=(contextWidth>=300&&contextWidth<=1500?contextWidth:800)/1000.f;
    renderer.contextMenu.left=static_cast<int>(GetPrivateProfileIntW(L"VR",L"ContextMenuCropLeft",0,settingsPath.c_str()));
    renderer.contextMenu.top=static_cast<int>(GetPrivateProfileIntW(L"VR",L"ContextMenuCropTop",0,settingsPath.c_str()));
    renderer.contextMenu.right=static_cast<int>(GetPrivateProfileIntW(L"VR",L"ContextMenuCropRight",1000,settingsPath.c_str()));
    renderer.contextMenu.bottom=static_cast<int>(GetPrivateProfileIntW(L"VR",L"ContextMenuCropBottom",1000,settingsPath.c_str()));
    if(!renderer.Connect()){
        InterlockedExchange(&source.shared->hostError,renderer.error);
        WriteStatus(renderer,&source,{},nullptr,"runtime_error");return 3;
    }
    source.PublishConfiguration(renderer);
    const bool directGPU=GetPrivateProfileIntW(L"VR",L"MetaDirectGPUUpload",1,settingsPath.c_str())!=0;
    GPUFrame::Consumer gpu;gpu.Open(pid,renderer.device,renderer.context,true,directGPU);renderer.gpuReason=gpu.reason;
    Log(directGPU?"Meta GPU images use fenced shared-slot leases and direct opaque uploads.":"Meta GPU images use intermediate private copies (baseline).");
    Log(renderer.completedScenePairs?"Meta scene updates wait for complete left/right capture pairs.":"Meta scene updates use the latest available eye images (baseline).");
    AudioHint::Writer audio;audio.Open(pid,1);DWORD lastAudio=GetTickCount();audio.Publish(renderer.AudioEndpoint());
    CapturedEye eyes[2]{};
    VRRecording::Capture recording(pid);
    ovrSessionStatus status{};
    DWORD start=GetTickCount(),lastStatus=start,lastWaitingMessage=start,lastSubmitTick=0;
    std::uint64_t lastSpecialFrameId=0;
    int exitCode=0;
    while(source.Running()&&(!seconds||GetTickCount()-start<seconds*1000)){
        if(GetTickCount()-lastAudio>=2000){lastAudio=GetTickCount();audio.Publish(renderer.AudioEndpoint());}
        const LONG panelWidth=InterlockedCompareExchange(&source.shared->panelWidthMm,0,0);
        const LONG panelDistance=InterlockedCompareExchange(&source.shared->panelDistanceMm,0,0);
        renderer.panelWidth=(panelWidth>=1500&&panelWidth<=6000?panelWidth:3600)/1000.f;
        renderer.panelDistance=(panelDistance>=750&&panelDistance<=4000?panelDistance:2000)/1000.f;
        if(!renderer.Status(status)){exitCode=4;break;}
        InterlockedExchange(&source.shared->hostHeartbeatTick,static_cast<LONG>(GetTickCount()));
        InterlockedExchange(&source.shared->hostVisible,status.IsVisible?1:0);
        InterlockedExchange(&source.shared->hostHmdPresent,status.HmdPresent?1:0);
        if(status.ShouldQuit||status.DisplayLost){
            renderer.Error(ovrError_DisplayLost,"Meta requested compositor shutdown or the Link display was lost. Toggle F9 after reconnecting.");exitCode=4;break;
        }
        bool changed[2]{};
        gpu.Tick();ReadEyes(*source.shared,eyes,start,changed,&gpu);
        if(useWgc){
            const DWORD minimum[2]{start,start};
            const VRIPC::EyeMetadata current[2]{eyes[0].metadata,eyes[1].metadata};
            ID3D11Texture2D* const keep[2]{eyes[0].gpuTexture.get(),eyes[1].gpuTexture.get()};
            VRIPC::EyeMetadata meta[2]{}; ID3D11Texture2D* textures[2]{};
            if(BloodMoneyWgc::ReadLatest(wgc,pid,renderer.device,renderer.context,minimum,current,keep,meta,textures)&&
               ValidMetadata(meta[0])&&ValidMetadata(meta[1])){
                for(unsigned side=0;side<2;++side){
                    auto& eye=eyes[side];eye.metadata=meta[side];eye.wgc=true;eye.omittedMono=false;
                    textures[side]->AddRef();eye.gpuTexture={textures[side],[](ID3D11Texture2D* p){p->Release();}};
                    eye.gpuLease.reset();eye.pixels.clear();eye.sourceRate.Observe(GetTickCount());changed[side]=true;
                }
                ++wgcPairs;
            }
        }
        renderer.gpuReason=eyes[0].wgc&&eyes[1].wgc?"wgc_active":gpu.reason;renderer.gpuCopies=gpu.copies+2*wgcPairs;renderer.gpuBytesAvoided=gpu.bytesAvoided;renderer.gpuDirectReads=gpu.directReads;
        const DWORD now=GetTickCount();
        const bool paired=ScenePair::Required(renderer.completedScenePairs,eyes[0].metadata.frameId,eyes[1].metadata.frameId);
        const auto decision=ChooseFrames(eyes,now,lastSpecialFrameId,renderer.completedScenePairs,
            !paired||StableSceneRead(*source.shared,eyes));
        renderer.pendingScenePair=decision.pendingScenePair;
        if(decision.pendingScenePair&&renderer.lastDeferredFrame!=eyes[0].metadata.frameId){
            renderer.lastDeferredFrame=eyes[0].metadata.frameId;++renderer.deferredScenePairs;
        }
        const bool scene=decision.scene;
        const bool scope=decision.scope;
        const bool eyeLayer=scene||scope;
        const unsigned monoEye=decision.monoEye;
        if(decision.canDisplay){
            const auto& selected=eyes[scene?0:monoEye].metadata;
            const char* mode=decision.mode;
            const bool modeChanged=std::strcmp(renderer.renderMode,mode)!=0;
            const bool recreate=renderer.width!=selected.width||renderer.height!=selected.height;
            if(!renderer.EnsureChains(selected.width,selected.height)){exitCode=5;break;}
            if(recreate){eyes[0].uploaded=eyes[1].uploaded=false;changed[0]=changed[1]=true;}
            for(unsigned eye=0;eye<2;++eye){
                // EnsureChains runs only when dimensions change. Restore the
                // full viewport on scope exit even at unchanged resolution.
                renderer.layer.Viewport[eye]=scope?ScopeViewport(selected.width,selected.height,
                    SymmetricScopeFov(renderer.hmd.DefaultEyeFov)):
                    ovrRecti{{0,0},{static_cast<int>(selected.width),static_cast<int>(selected.height)}};
            }
            bool uploadFailed=false;
            for(unsigned eye=0;eye<2;++eye){
                if(!eyeLayer&&eye!=monoEye)continue;
                const unsigned sourceEye=scope?monoEye:eye;
                if(eyes[eye].HasUploaded(eyes[sourceEye])&&!modeChanged)continue;
                const auto& f=eyes[sourceEye].metadata;
                ovrPosef pose{};pose.Orientation.w=1;
                ovrFovPort fov=renderer.hmd.DefaultEyeFov[eye];
                if(eyeLayer){
                    pose=EyePose(f,renderer.eyeDescription[eye].HmdToEyeOffset);
                    fov=scope?SymmetricScopeFov(renderer.hmd.DefaultEyeFov):
                        ovrFovPort{f.fov[2],f.fov[3],f.fov[0],f.fov[1]};
                }
                if(!renderer.Upload(eye,eyes[sourceEye].pixels.data(),f.stride,pose,fov,eyes[sourceEye].gpuTexture.get(),eyes[sourceEye].gpuLease)){uploadFailed=true;break;}
                eyes[eye].uploaded=true;eyes[eye].uploadedSequence=eyes[sourceEye].sequence;
                eyes[eye].uploadedFrameId=eyes[sourceEye].metadata.frameId;
                eyes[eye].uploadedTransportEpoch=eyes[sourceEye].transportEpoch;
            }
            if(uploadFailed){exitCode=5;break;}
            renderer.SetRenderMode(mode);
            if(!scene){renderer.lastMonoEye=monoEye;renderer.lastMonoTick=selected.tick;
                renderer.lastMonoUi=selected.poseValid==VRIPC::kUiFrame||selected.poseValid==VRIPC::kContextFrame;
                renderer.lastMonoContext=selected.poseValid==VRIPC::kContextFrame;}
            if(scope)renderer.lastScopeSampleTime=selected.sensorTime;
            if(changed[0]||changed[1]||modeChanged||GetTickCount()-lastSubmitTick>50){
                const double sampleTime=scene?std::min(eyes[0].metadata.sensorTime,eyes[1].metadata.sensorTime):
                    scope?selected.sensorTime:0;
                if(scene)renderer.lastSceneSampleTime=sampleTime;
                if(!renderer.Submit(sampleTime,!eyeLayer,monoEye,decision.context)){exitCode=6;break;}
                if(scene&&(renderer.submittedSceneFrameId[0]!=eyes[0].metadata.frameId||renderer.submittedSceneFrameId[1]!=eyes[1].metadata.frameId)){
                    for(unsigned eye=0;eye<2;++eye){renderer.submittedSceneFrameId[eye]=eyes[eye].metadata.frameId;renderer.submittedSceneTick[eye]=eyes[eye].metadata.tick;}
                    ++renderer.scenePairUpdates;renderer.scenePairRate.Observe(GetTickCount());
                    if(eyes[0].metadata.frameId>=eyes[1].metadata.frameId)++renderer.mixedScenePairUpdates;
                }
                lastSubmitTick=GetTickCount();
                InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
            }else Sleep(1);
        }else{
            // Retain the committed tracked layer through missing eye frames.
            // Never replace a scene by a differently projected quad or combine
            // a pre-scope eye with the first returning stereo eye.
            if(renderer.CanHoldScene()){
                // Waiting for the right eye is normal, not a render-mode
                // transition. A transition would log every half pair and force
                // redundant uploads when the pair completes.
                if(!decision.pendingScenePair)renderer.SetRenderMode("scene_hold");
                if(now-lastSubmitTick>50){
                    // Textures, RenderPose and FOV are still the same committed
                    // pair. Re-submit it for compositor head reprojection.
                    if(!renderer.HoldScene(decision.pendingScenePair)){exitCode=6;break;}
                    lastSubmitTick=now;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            }else if(std::strcmp(renderer.renderMode,"scope")==0&&now-renderer.lastMonoTick<=1000){
                if(now-lastSubmitTick>50){
                    if(!renderer.Submit(renderer.lastScopeSampleTime)){exitCode=6;break;}
                    lastSubmitTick=now;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            }else if(renderer.quad.ColorTexture&&std::strcmp(renderer.renderMode,"scene")!=0&&
                     std::strcmp(renderer.renderMode,"scope")!=0){
                const bool contextFrame=renderer.lastMonoContext&&now-renderer.lastMonoTick<=250;
                const char* mode=contextFrame?"context":renderer.lastMonoUi&&now-renderer.lastMonoTick<=1000?"ui":"stale";
                renderer.SetRenderMode(mode);
                if(now-lastSubmitTick>50){
                    if(!renderer.Submit(0,true,renderer.lastMonoEye,contextFrame)){exitCode=6;break;}
                    lastSubmitTick=now;
                    InterlockedExchange(&source.shared->hostSubmittedFrames,static_cast<LONG>(renderer.submitted));
                }
            }else renderer.SetRenderMode("waiting");
            if(!decision.pendingScenePair&&GetTickCount()-lastWaitingMessage>5000){Log("Waiting for a menu, a scope frame or two valid scene eye frames. Keep the game window rendering.");lastWaitingMessage=GetTickCount();}
            Sleep(decision.pendingScenePair?1:2);
        }
        recording.Tick(renderer.device,renderer.context,now,[&](unsigned eye){
            return VRRecording::Eye{eyes[eye].metadata,eyes[eye].gpuTexture.get(),eyes[eye].gpuLease.get()};
        });
        if(GetTickCount()-lastStatus>1000){WriteStatus(renderer,&source,status,eyes,renderer.submitted?"submitting":"waiting_for_eyes");lastStatus=GetTickCount();}
    }
    if(renderer.error)InterlockedExchange(&source.shared->hostError,renderer.error);
    InterlockedExchange(&source.shared->hostReady,0);
    WriteStatus(renderer,&source,status,eyes,exitCode?"stopped_error":"stopped");
    Log("Meta compositor host stopped.");return exitCode;
}

int RunDiagnostic(bool pattern,unsigned seconds,bool flat=false) {
    MetaRenderer renderer;
    if(!renderer.Connect()){WriteStatus(renderer,nullptr,{},nullptr,"runtime_error");return 3;}
    ovrSessionStatus status{};
    if(!renderer.Status(status)){WriteStatus(renderer,nullptr,{},nullptr,"runtime_error");return 4;}
    if(!pattern){
        char message[180];std::snprintf(message,sizeof(message),"Native rendering check: HMD present=%d, mounted=%d; Meta D3D11 device ready.",status.HmdPresent,status.HmdMounted);Log(message);
        WriteStatus(renderer,nullptr,status,nullptr,"check_passed");return 0;
    }
    renderer.SetRenderMode(flat?"ui":"scene");
    constexpr unsigned width=1024,height=1024;
    if(!renderer.EnsureChains(width,height)){WriteStatus(renderer,nullptr,status,nullptr,"swapchain_error");return 5;}
    std::vector<unsigned char> pixels[2];
    for(unsigned eye=0;eye<2;++eye){
        pixels[eye].resize(width*height*4);
        for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){
            unsigned char* color=pixels[eye].data()+(y*width+x)*4;
            const bool line=(x%128)<4||(y%128)<4;
            const bool center=std::abs(static_cast<int>(x)-512)<5||std::abs(static_cast<int>(y)-512)<5;
            color[0]=line?90:12;color[1]=line?90:12;color[2]=line?90:12;color[3]=255;
            if(center){color[0]=eye?220:30;color[1]=eye?220:30;color[2]=eye?30:220;}
        }
    }
    Log(flat?"Submitting a native mono menu-quad diagnostic to the headset.":
        "Submitting a native left/red right/cyan grid diagnostic to the headset.");
    const DWORD start=GetTickCount();
    int exitCode=0;
    while(GetTickCount()-start<seconds*1000){
        if(!renderer.Status(status)||status.ShouldQuit||status.DisplayLost){exitCode=4;break;}
        const double sampleTime=renderer.getTime();
        ovrTrackingState tracking{};tracking.HeadPose.ThePose.Orientation.w=1;
        if(!flat){
            const double displayTime=renderer.getDisplayTime(renderer.session,static_cast<long long>(renderer.submitted+1));
            tracking=renderer.getTracking(renderer.session,displayTime,ovrTrue);
            if((tracking.StatusFlags&ovrStatus_OrientationTracked)==0||!FinitePose(tracking.HeadPose.ThePose)){Sleep(5);continue;}
        }
        bool failed=false;
        for(unsigned eye=0;eye<2;++eye){
            ovrPosef pose=tracking.HeadPose.ThePose;
            const auto offset=Rotate(pose.Orientation,renderer.eyeDescription[eye].HmdToEyeOffset);
            pose.Position.x+=offset.x;pose.Position.y+=offset.y;pose.Position.z+=offset.z;
            if(!renderer.Upload(eye,pixels[eye].data(),width*4,pose,renderer.hmd.DefaultEyeFov[eye])){failed=true;break;}
        }
        if(failed){exitCode=5;break;}
        if(!renderer.Submit(sampleTime,flat)){exitCode=6;break;}
    }
    if(!exitCode&&renderer.submitted==0){renderer.Error(kBadFrame,"No valid tracking pose was available during the native display diagnostic.");exitCode=7;}
    WriteStatus(renderer,nullptr,status,nullptr,exitCode?"diagnostic_error":"diagnostic_finished");
    char message[160];std::snprintf(message,sizeof(message),"Native diagnostic finished: %llu frames submitted; result %d.",renderer.submitted,renderer.lastSubmit);Log(message);return exitCode;
}

} // namespace

int wmain(int argc,wchar_t** argv) {
    DWORD pid=0;bool check=false,pattern=false,flat=false;unsigned seconds=0;
    for(int i=1;i<argc;++i){
        if(std::wcscmp(argv[i],L"--pid")==0&&i+1<argc)pid=std::wcstoul(argv[++i],nullptr,10);
        else if(std::wcscmp(argv[i],L"--seconds")==0&&i+1<argc)seconds=std::min(30u,static_cast<unsigned>(std::wcstoul(argv[++i],nullptr,10)));
        else if(std::wcscmp(argv[i],L"--check")==0)check=true;
        else if(std::wcscmp(argv[i],L"--test-pattern")==0)pattern=true;
        else if(std::wcscmp(argv[i],L"--test-ui")==0){pattern=true;flat=true;}
        else {std::fprintf(stderr,"Usage: BloodMoneyVRHost --pid GAME_PID [--seconds N] | --check | --test-pattern [--seconds N] | --test-ui [--seconds N]\n");return 1;}
    }
    if(!pid&&!check&&!pattern){std::fprintf(stderr,"Enable VR output with F9 in the game, or use --check / --test-pattern.\n");return 1;}
    wchar_t path[MAX_PATH];GetModuleFileNameW(nullptr,path,MAX_PATH);
    outputDirectory=path;const auto slash=outputDirectory.find_last_of(L"\\/");
    outputDirectory=slash==std::wstring::npos?L"":outputDirectory.substr(0,slash+1);
    logFile=RuntimePaths::OpenLog(RuntimePaths::File(outputDirectory,L"BloodMoneyVR.log"));
    Log("BloodMoney native Meta compositor host 0.7.2 (x64).");
    const int result=(check||pattern)?RunDiagnostic(pattern,seconds?seconds:5,flat):RunCapture(pid,seconds);
    if(logFile){std::fclose(logFile);logFile=nullptr;}return result;
}
