#define wmain OpenXRHostEntryPoint
#include "openxr_host.cpp"
#undef wmain
#include <cassert>
#include <limits>
#include <memory>
#include "vr_ipc_fixture.hpp"
#include <map>
#include <cstdint>

namespace {
struct TestIni {
    std::wstring path;
    TestIni(){wchar_t folder[MAX_PATH]{},file[MAX_PATH]{};assert(GetTempPathW(MAX_PATH,folder)&&GetTempFileNameW(folder,L"BMV",0,file));path=file;}
    ~TestIni(){DeleteFileW(path.c_str());}
    void Set(const wchar_t* key,const wchar_t* value){assert(WritePrivateProfileStringW(L"VR",key,value,path.c_str()));}
};
void PairSettingsTests(){
    TestIni ini;
    auto meta=[&](){return ScenePair::Enabled(ini.path,L"MetaCompletedScenePairs");};
    auto xr=[&](){return ScenePair::Enabled(ini.path,L"OpenXRCompletedScenePairs");};
    assert(meta()&&xr()); // Native Meta, SteamVR, VDXR and Oculus XR use one default.
    ini.Set(L"CompletedScenePairs",L"0");assert(!meta()&&!xr());
    ini.Set(L"MetaCompletedScenePairs",L"1");assert(meta()&&!xr());
    ini.Set(L"OpenXRCompletedScenePairs",L"1");assert(meta()&&xr());
    ini.Set(L"CompletedScenePairs",L"1");ini.Set(L"MetaCompletedScenePairs",L"0");ini.Set(L"OpenXRCompletedScenePairs",L"0");
    assert(!meta()&&!xr()); // Existing explicit baseline overrides stay effective.
    ini.Set(L"MetaCompletedScenePairs",nullptr);ini.Set(L"OpenXRCompletedScenePairs",nullptr);assert(meta()&&xr());
    assert(!ScenePair::Complete(0,1)&&!ScenePair::Complete(2,2)&&!ScenePair::Complete(3,2));
    assert(ScenePair::Complete(1,4)&&!ScenePair::Complete(1,4,false));
    const auto left=ScenePair::Stamp+8;
    assert(ScenePair::Required(false,left,left+3)&&!ScenePair::Complete(left,left+3));
    assert(ScenePair::Complete(left,left+1)&&!ScenePair::Complete(left,left+1,false));
    assert(!ScenePair::Complete(left+1,left+2)&&!ScenePair::Complete(8,left+1));
    const ScenePair::Pending staged{left,12,5,100,60,61};
    assert(staged.Right(12,5,170,false,60,61)==left+1&&staged.Right(12,5,176,false,60,61)==0);
    assert(staged.Right(12,5,176,true,60,61)==left+1&&staged.Right(12,5,351,true,60,61)==0);
    assert(!staged.Right(13,5,101,false,60,61)&&!staged.Right(12,6,101,false,60,61));
    assert(!staged.Right(12,5,102,false,59,61)&&!staged.Right(12,5,102,false,60,62));
}
namespace ReferenceFixture {
bool stage=false;std::vector<XrReferenceSpaceCreateInfo> requests;unsigned released=0;
XrTime boundary=0;XrPosef headBefore{},headAfter{};
XrResult XRAPI_PTR LocateBoundary(XrSpace,XrSpace,XrTime time,XrSpaceLocation* result){
    if(time!=boundary-1&&time!=boundary)return XR_ERROR_TIME_INVALID;
    result->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
    result->pose=time==boundary?headAfter:headBefore;return XR_SUCCESS;
}
XrResult XRAPI_PTR Enumerate(XrSession,std::uint32_t capacity,std::uint32_t* count,XrReferenceSpaceType* output){
    *count=stage?3:2;
    if(capacity){assert(capacity==*count);output[0]=XR_REFERENCE_SPACE_TYPE_VIEW;output[1]=XR_REFERENCE_SPACE_TYPE_LOCAL;if(stage)output[2]=XR_REFERENCE_SPACE_TYPE_STAGE;}
    return XR_SUCCESS;
}
XrResult XRAPI_PTR Create(XrSession,const XrReferenceSpaceCreateInfo* info,XrSpace* result){
    assert(info->type==XR_TYPE_REFERENCE_SPACE_CREATE_INFO);requests.push_back(*info);
    *result=reinterpret_cast<XrSpace>(static_cast<std::uintptr_t>(requests.size()));return XR_SUCCESS;
}
XrResult XRAPI_PTR Destroy(XrSpace){++released;return XR_SUCCESS;}
}
void ReferenceSpaceTests(){
    TestIni ini;
    for(unsigned mode=0;mode<4;++mode){
        ReferenceFixture::stage=mode==0;ReferenceFixture::requests.clear();ReferenceFixture::released=0;
        ini.Set(L"OpenXRLocalFloorMillimeters",mode==2?L"2300":mode==3?L"9000":nullptr);
        {OpenXRRenderer renderer;renderer.api.EnumerateReferenceSpaces=ReferenceFixture::Enumerate;
            renderer.api.CreateReferenceSpace=ReferenceFixture::Create;renderer.api.DestroySpace=ReferenceFixture::Destroy;
            assert(renderer.CreateSpaces(ini.path)&&ReferenceFixture::requests.size()==2);
            const auto& world=ReferenceFixture::requests[0];const auto& view=ReferenceFixture::requests[1];
            const float offset=mode==0?0:mode==1?1.7f:mode==2?2.3f:2.5f;
            assert(world.referenceSpaceType==(mode==0?XR_REFERENCE_SPACE_TYPE_STAGE:XR_REFERENCE_SPACE_TYPE_LOCAL));
            assert(std::fabs(world.poseInReferenceSpace.position.y+offset)<1e-5f&&renderer.localFloorOffset==offset);
            assert(world.poseInReferenceSpace.position.x==0&&world.poseInReferenceSpace.position.z==0&&world.poseInReferenceSpace.orientation.w==1);
            assert(view.referenceSpaceType==XR_REFERENCE_SPACE_TYPE_VIEW&&view.poseInReferenceSpace.orientation.w==1);
            assert(view.poseInReferenceSpace.position.x==0&&view.poseInReferenceSpace.position.y==0&&view.poseInReferenceSpace.position.z==0);
        }
        assert(ReferenceFixture::released==2);
    }
}
XrResult XRAPI_PTR NativeAudioFixture(XrInstance,wchar_t* value){std::wcscpy(value,L"Runtime endpoint");return XR_SUCCESS;}
XrResult XRAPI_PTR EmptyAudioFixture(XrInstance,wchar_t* value){value[0]=0;return XR_SUCCESS;}
XrResult XRAPI_PTR FailedAudioFixture(XrInstance,wchar_t*){return XR_ERROR_RUNTIME_FAILURE;}
struct DefaultAudioFixture {
    inline static HANDLE entered=nullptr,resume=nullptr,finished=nullptr;
    inline static volatile LONG endpoint=0,thread=0,blockNext=1;
    ~DefaultAudioFixture(){SetEvent(finished);}
    std::wstring Read(){
        InterlockedExchange(&thread,LONG(GetCurrentThreadId()));
        if(InterlockedExchange(&blockNext,0)){
            SetEvent(entered);
            if(WaitForSingleObject(resume,2000)!=WAIT_OBJECT_0)return {};
        }
        switch(Atomic(endpoint)){
        case 1:return L"Steam playback endpoint";
        case 2:return L"Virtual Desktop Audio";
        default:return {};
        }
    }
};
void AudioEndpointTests(){
    OpenXRRenderer renderer;
    assert(renderer.RuntimeAudioEndpoint().empty());
    renderer.getAudioOutput=NativeAudioFixture;
    assert(renderer.RuntimeAudioEndpoint()==L"Runtime endpoint");
    renderer.getAudioOutput=EmptyAudioFixture;
    assert(renderer.RuntimeAudioEndpoint().empty());
    renderer.getAudioOutput=FailedAudioFixture;
    assert(renderer.RuntimeAudioEndpoint().empty());

    DefaultAudioFixture::entered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    DefaultAudioFixture::resume=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    DefaultAudioFixture::finished=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(DefaultAudioFixture::entered&&DefaultAudioFixture::resume&&DefaultAudioFixture::finished);
    {
        HostAudioEndpoint::Monitor<DefaultAudioFixture> monitor;
        monitor.Start(1);
        assert(WaitForSingleObject(DefaultAudioFixture::entered,2000)==WAIT_OBJECT_0);
        assert(DWORD(Atomic(DefaultAudioFixture::thread))!=GetCurrentThreadId());
        std::wstring endpoint;
        assert(!monitor.ReadChanged(endpoint));
        InterlockedExchange(&DefaultAudioFixture::endpoint,1);SetEvent(DefaultAudioFixture::resume);
        const auto waitFor=[&](const wchar_t* expected){
            const auto start=GetTickCount();
            do{if(monitor.ReadChanged(endpoint)&&endpoint==expected)return true;Sleep(1);}
            while(GetTickCount()-start<2000);
            return false;
        };
        assert(waitFor(L"Steam playback endpoint"));
        assert(!monitor.ReadChanged(endpoint));
        InterlockedExchange(&DefaultAudioFixture::endpoint,2);
        assert(waitFor(L"Virtual Desktop Audio"));
        InterlockedExchange(&DefaultAudioFixture::endpoint,0);
        assert(waitFor(L""));
        ResetEvent(DefaultAudioFixture::entered);ResetEvent(DefaultAudioFixture::resume);
        InterlockedExchange(&DefaultAudioFixture::blockNext,1);
        assert(WaitForSingleObject(DefaultAudioFixture::entered,2000)==WAIT_OBJECT_0);
    }
    assert(WaitForSingleObject(DefaultAudioFixture::finished,0)==WAIT_TIMEOUT);
    SetEvent(DefaultAudioFixture::resume);
    assert(WaitForSingleObject(DefaultAudioFixture::finished,2000)==WAIT_OBJECT_0);
    CloseHandle(DefaultAudioFixture::entered);CloseHandle(DefaultAudioFixture::resume);
    CloseHandle(DefaultAudioFixture::finished);
}
struct WgcSessionFixture {
    inline static HANDLE closing=nullptr,resume=nullptr,finished=nullptr;
    unsigned generation=0;
    ~WgcSessionFixture(){SetEvent(finished);}
    void Close(){
        if(generation==1){
            SetEvent(closing);
            assert(WaitForSingleObject(resume,5000)==WAIT_OBJECT_0);
        }
        generation=0;
    }
    BloodMoneyWgc::CapturePools Open(DWORD,ID3D11Device*,const BloodMoneyWgc::WindowOffer& offer){
        generation=offer.generation;
        return {{generation}};
    }
};
void WgcLifecycleTests(){
    using namespace BloodMoneyWgc;
    GPUFrame::Handle closing,resume,finished;
    WgcSessionFixture::closing=closing.p=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    WgcSessionFixture::resume=resume.p=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    WgcSessionFixture::finished=finished.p=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(closing.p&&resume.p&&finished.p);
    CaptureWorker<WgcSessionFixture> worker;
    assert(worker.Start(GetCurrentProcessId(),nullptr));
    worker.Request({1,3840,2160,{}});
    const auto waitFor=[&](unsigned generation){
        const auto started=GetTickCount();
        do {
            if(worker.Latest().status.generation==generation)return true;
            Sleep(1);
        }while(DWORD(GetTickCount()-started)<2000);
        return false;
    };
    assert(waitFor(1));
    worker.Request({2,3840,2160,{}});
    assert(WaitForSingleObject(closing.p,2000)==WAIT_OBJECT_0);
    assert(worker.Latest().status.generation==0);
    worker.Request({3,3840,2160,{}});
    SetEvent(resume.p);
    assert(waitFor(3));
    ResetEvent(closing.p);ResetEvent(resume.p);
    worker.Request({1,3840,2160,{}});
    assert(waitFor(1));
    worker.Request({});
    assert(WaitForSingleObject(closing.p,2000)==WAIT_OBJECT_0);
    worker.Stop();
    assert(WaitForSingleObject(finished.p,0)==WAIT_TIMEOUT);
    SetEvent(resume.p);
    assert(WaitForSingleObject(finished.p,2000)==WAIT_OBJECT_0);
}
unsigned waits=0,begins=0,ends=0,sessionBegins=0,sessionEnds=0,created=0,destroyed=0;
bool render=false,referenceChange=false;XrResult waitResult=XR_SUCCESS,beginResult=XR_SUCCESS;std::vector<XrSessionState> events;
unsigned expectedLayers=0;
XrResult syncResult=XR_SUCCESS;bool handPosition=true,floatActive=true;float floatInput=1.7f;
bool aimActive[2]{true,true},aimOrientation=true;unsigned aimLocates=0;
std::map<std::string,XrPath> bindingPaths;std::map<std::string,XrAction> bindingActions;
std::vector<std::pair<XrAction,XrPath>> bindingSpaces;unsigned suggestedProfiles=0,spacesDestroyed=0;
XrResult XRAPI_PTR Wait(XrSession,const XrFrameWaitInfo*,XrFrameState* frame){++waits;frame->predictedDisplayTime=123456789;frame->shouldRender=render;return waitResult;}
XrResult XRAPI_PTR Begin(XrSession,const XrFrameBeginInfo*){++begins;return beginResult;}
XrResult XRAPI_PTR End(XrSession,const XrFrameEndInfo* frame){++ends;assert(frame->displayTime==123456789);assert(frame->layerCount==expectedLayers);return XR_SUCCESS;}
XrResult XRAPI_PTR Poll(XrInstance,XrEventDataBuffer* event){
    if(referenceChange){referenceChange=false;auto* change=reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(event);
        change->type=XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING;change->session=reinterpret_cast<XrSession>(1);
        change->referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;change->changeTime=987654321;return XR_SUCCESS;}
    if(events.empty())return XR_EVENT_UNAVAILABLE;auto* state=reinterpret_cast<XrEventDataSessionStateChanged*>(event);
    state->type=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;state->session=reinterpret_cast<XrSession>(1);state->state=events.front();events.erase(events.begin());return XR_SUCCESS;
}
XrResult XRAPI_PTR BeginSession(XrSession,const XrSessionBeginInfo* info){++sessionBegins;assert(info->primaryViewConfigurationType==XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);return XR_SUCCESS;}
XrResult XRAPI_PTR EndSession(XrSession){++sessionEnds;return XR_SUCCESS;}
XrResult XRAPI_PTR CreateChain(XrSession,const XrSwapchainCreateInfo* create,XrSwapchain* chain){
    assert(create->sampleCount==1&&create->arraySize==1&&create->mipCount==1&&create->faceCount==1);
    assert(create->usageFlags&XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT);++created;*chain=reinterpret_cast<XrSwapchain>(static_cast<std::uintptr_t>(created));return XR_SUCCESS;
}
XrResult XRAPI_PTR DestroyChain(XrSwapchain){++destroyed;return XR_SUCCESS;}
XrResult XRAPI_PTR Images(XrSwapchain,std::uint32_t capacity,std::uint32_t* count,XrSwapchainImageBaseHeader* images){
    *count=2;if(capacity){assert(capacity==2);auto* d=reinterpret_cast<XrSwapchainImageD3D11KHR*>(images);for(unsigned i=0;i<2;++i){assert(d[i].type==XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR);d[i].texture=reinterpret_cast<ID3D11Texture2D*>(1);}}return XR_SUCCESS;
}
XrResult XRAPI_PTR FloatState(XrSession,const XrActionStateGetInfo*,XrActionStateFloat* value){value->isActive=floatActive;value->currentState=floatInput;return XR_SUCCESS;}
XrResult XRAPI_PTR BoolState(XrSession,const XrActionStateGetInfo*,XrActionStateBoolean* value){value->isActive=XR_FALSE;value->currentState=XR_TRUE;return XR_SUCCESS;}
XrResult XRAPI_PTR Sync(XrSession,const XrActionsSyncInfo*){return syncResult;}
XrResult XRAPI_PTR PoseState(XrSession,const XrActionStateGetInfo* get,XrActionStatePose* value){
    value->isActive=get->action==reinterpret_cast<XrAction>(7)?aimActive[get->subactionPath==11?1:0]:XR_TRUE;return XR_SUCCESS;
}
XrResult XRAPI_PTR VectorState(XrSession,const XrActionStateGetInfo*,XrActionStateVector2f* value){value->isActive=XR_TRUE;value->currentState={2,-2};return XR_SUCCESS;}
XrResult XRAPI_PTR Locate(XrSpace space,XrSpace,XrTime,XrSpaceLocation* location){
    if(space==reinterpret_cast<XrSpace>(4)||space==reinterpret_cast<XrSpace>(5)){
        ++aimLocates;location->pose=OpenXRPolicy::Identity();
        location->pose.orientation=space==reinterpret_cast<XrSpace>(4)?XrQuaternionf{.5f,.5f,.5f,.5f}:XrQuaternionf{0,-.70710678f,0,.70710678f};
        location->pose.position={99,98,97};location->locationFlags=aimOrientation?XR_SPACE_LOCATION_ORIENTATION_VALID_BIT:0;return XR_SUCCESS;
    }
    location->pose=OpenXRPolicy::Identity();location->pose.position={.2f,1.7f,-.3f};
    location->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if(space==reinterpret_cast<XrSpace>(1)||handPosition)location->locationFlags|=XR_SPACE_LOCATION_POSITION_VALID_BIT;return XR_SUCCESS;
}
XrResult XRAPI_PTR BindingPath(XrInstance,const char* text,XrPath* path){
    const auto entry=bindingPaths.emplace(text,static_cast<XrPath>(bindingPaths.size()+1));*path=entry.first->second;return XR_SUCCESS;
}
XrResult XRAPI_PTR BindingSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet* set){*set=reinterpret_cast<XrActionSet>(1);return XR_SUCCESS;}
XrResult XRAPI_PTR BindingAction(XrActionSet,const XrActionCreateInfo* info,XrAction* action){
    assert(info->countSubactionPaths==2&&info->subactionPaths[0]==bindingPaths.at("/user/hand/left")&&info->subactionPaths[1]==bindingPaths.at("/user/hand/right"));
    if(!std::strcmp(info->actionName,"hand_pose")||!std::strcmp(info->actionName,"hand_aim_pose"))assert(info->actionType==XR_ACTION_TYPE_POSE_INPUT);
    *action=reinterpret_cast<XrAction>(static_cast<std::uintptr_t>(bindingActions.size()+1));
    assert(bindingActions.emplace(info->actionName,*action).second);return XR_SUCCESS;
}
XrResult XRAPI_PTR BindingSuggest(XrInstance,const XrInteractionProfileSuggestedBinding* suggestion){
    ++suggestedProfiles;
    for(const auto* hand:{"/user/hand/left","/user/hand/right"})for(const auto* pose:{"grip","aim"}){
        const auto path=bindingPaths.at(std::string(hand)+"/input/"+pose+"/pose");
        const auto action=bindingActions.at(!std::strcmp(pose,"grip")?"hand_pose":"hand_aim_pose");bool found=false;
        for(unsigned i=0;i<suggestion->countSuggestedBindings;++i)if(suggestion->suggestedBindings[i].action==action&&suggestion->suggestedBindings[i].binding==path)found=true;
        assert(found);
    }return XR_SUCCESS;
}
XrResult XRAPI_PTR BindingSpace(XrSession,const XrActionSpaceCreateInfo* info,XrSpace* space){
    assert(info->action==bindingActions.at("hand_pose")||info->action==bindingActions.at("hand_aim_pose"));
    assert(info->subactionPath==bindingPaths.at("/user/hand/left")||info->subactionPath==bindingPaths.at("/user/hand/right"));
    assert(info->poseInActionSpace.orientation.w==1&&info->poseInActionSpace.orientation.x==0&&info->poseInActionSpace.position.x==0);
    const auto pair=std::make_pair(info->action,info->subactionPath);assert(std::find(bindingSpaces.begin(),bindingSpaces.end(),pair)==bindingSpaces.end());bindingSpaces.push_back(pair);
    *space=reinterpret_cast<XrSpace>(static_cast<std::uintptr_t>(100+bindingSpaces.size()));return XR_SUCCESS;
}
XrResult XRAPI_PTR BindingAttach(XrSession,const XrSessionActionSetsAttachInfo* info){assert(info->countActionSets==1&&info->actionSets[0]==reinterpret_cast<XrActionSet>(1));return XR_SUCCESS;}
XrResult XRAPI_PTR BindingDestroySpace(XrSpace){++spacesDestroyed;return XR_SUCCESS;}

void PoseTests(){
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};location.pose=OpenXRPolicy::Identity();location.pose.position={.5f,1.7f,-2};
    location.locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
    Hands::Pose pose;assert(OpenXRPolicy::ConvertPose(location,3000000000,7,true,pose));
    assert(pose.orientationValid&&pose.positionValid&&pose.sensorTime==3&&pose.tick==7&&pose.position[1]==1.7f);
    assert(pose.rotation[0]==1&&pose.rotation[4]==1&&pose.rotation[8]==1);
    location.locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    assert(OpenXRPolicy::ConvertPose(location,100,8,false,pose)&&!pose.positionValid&&pose.position[1]==0);
    assert(!OpenXRPolicy::ConvertPose(location,100,8,true,pose)&&!pose.orientationValid);
    location.locationFlags|=XR_SPACE_LOCATION_POSITION_VALID_BIT;location.pose.orientation={0,.70710678f,0,.70710678f};
    assert(OpenXRPolicy::ConvertPose(location,100,8,true,pose)&&std::fabs(pose.rotation[2]-1)<1e-5f&&std::fabs(pose.rotation[6]+1)<1e-5f);
    location.pose.position.y=std::numeric_limits<float>::quiet_NaN();assert(!OpenXRPolicy::ConvertPose(location,100,8,true,pose));
    assert(OpenXRPolicy::Unit(std::numeric_limits<float>::infinity())==0&&OpenXRPolicy::Unit(2)==1&&OpenXRPolicy::Axis(-3)==-1);
    assert(OpenXRPolicy::ButtonMask(0,true,true,true,true)==0x100700&&OpenXRPolicy::ButtonMask(1,true,true,true,true)==7);
}
void ControllerBasisTests(){
    using namespace OpenXRPolicy;
    XrSpaceLocation grip{XR_TYPE_SPACE_LOCATION},aim{XR_TYPE_SPACE_LOCATION};
    grip.pose=Identity();grip.pose.orientation={.70710678f,0,0,.70710678f};grip.pose.position={-.3f,1.1f,-.5f};
    grip.locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
    aim.pose=Identity();aim.pose.orientation={.5f,.5f,.5f,.5f};
    aim.pose.position={std::numeric_limits<float>::quiet_NaN(),99,98};aim.locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    Hands::Pose output,head;assert(ConvertControllerPose(grip,&aim,1000000000,41,output));
    assert(output.positionValid&&output.orientationValid&&output.position[0]==-.3f&&output.position[1]==1.1f&&output.position[2]==-.5f);
    // +90 yaw followed by +90 local roll: pointing is -X, up is +Z.
    assert(std::fabs(output.rotation[2]-1)<1e-5f&&std::fabs(output.rotation[5])<1e-5f&&std::fabs(output.rotation[8])<1e-5f);
    assert(std::fabs(output.rotation[1])<1e-5f&&std::fabs(output.rotation[4])<1e-5f&&std::fabs(output.rotation[7]-1)<1e-5f);
    assert(output.tick==41&&output.sensorTime==1);
    // The other hand has its own position and aim orientation, not a reused or
    // mirrored left-hand pose. Its -90 yaw points along +X.
    grip.pose.position.x=.4f;aim.pose.orientation={0,-.70710678f,0,.70710678f};
    assert(ConvertControllerPose(grip,&aim,1000000000,42,output)&&output.position[0]==.4f&&std::fabs(output.rotation[2]+1)<1e-5f);
    // Generic/head conversion keeps the supplied orientation. Only controller
    // composition uses aim, independently of the selected OpenXR runtime.
    assert(ConvertPose(grip,1000000000,43,true,head)&&std::fabs(head.rotation[5]+1)<1e-5f);
    assert(std::fabs(head.rotation[2])<1e-5f&&std::fabs(output.rotation[2]+1)<1e-5f);
    assert(!ConvertControllerPose(grip,nullptr,1000000000,44,output)&&!output.orientationValid);
    aim.locationFlags=XR_SPACE_LOCATION_POSITION_VALID_BIT;assert(!ConvertControllerPose(grip,&aim,1000000000,44,output));
    aim.locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;aim.pose.orientation.w=std::numeric_limits<float>::quiet_NaN();
    assert(!ConvertControllerPose(grip,&aim,1000000000,44,output)&&!output.orientationValid);
    aim.pose=Identity();grip.locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    assert(!ConvertControllerPose(grip,&aim,1000000000,44,output));
    // Only aim orientation and grip position are needed; invalid aim position
    // and unavailable grip orientation cannot contaminate that composition.
    grip.locationFlags=XR_SPACE_LOCATION_POSITION_VALID_BIT;grip.pose.orientation.w=std::numeric_limits<float>::quiet_NaN();
    assert(ConvertControllerPose(grip,&aim,1000000000,44,output)&&output.position[0]==.4f);
}
void ActionBindingTests(){
    OpenXRRenderer renderer;renderer.api.StringToPath=BindingPath;renderer.api.CreateActionSet=BindingSet;renderer.api.CreateAction=BindingAction;
    renderer.api.SuggestInteractionProfileBindings=BindingSuggest;renderer.api.CreateActionSpace=BindingSpace;renderer.api.AttachSessionActionSets=BindingAttach;
    renderer.api.DestroySpace=BindingDestroySpace;
    assert(renderer.CreateActions()&&bindingActions.size()==10&&suggestedProfiles==5&&bindingSpaces.size()==4);
    assert(renderer.actions.spaces[0]&&renderer.actions.spaces[1]&&renderer.actions.aimSpaces[0]&&renderer.actions.aimSpaces[1]);
    renderer.Close();assert(spacesDestroyed==4);renderer.Close();assert(spacesDestroyed==4);
}
VRIPC::EyeMetadata Metadata(unsigned tag,std::uint64_t id,DWORD tick){
    VRIPC::EyeMetadata m{};m.width=640;m.height=480;m.stride=2560;m.frameId=id;m.tick=tick;m.poseValid=tag;
    m.headOrientation[3]=1;m.headPosition[1]=1.7f;for(auto& f:m.fov)f=1;return m;
}
void FrameTests(){
    using namespace OpenXRPolicy;
    Eye eye[2]{{true,Metadata(VRIPC::kSceneFrame,1,500)},{true,Metadata(VRIPC::kSceneFrame,2,510)}};std::uint64_t special=0;
    auto d=Choose(eye,520,special);assert(d.scene&&d.display&&!d.scope);
    eye[0].metadata.tick=200;d=Choose(eye,520,special);assert(!d.scene&&!d.display);
    eye[0].metadata=Metadata(VRIPC::kUiFrame,3,520);d=Choose(eye,520,special);assert(!d.scene&&d.display&&d.mono==0&&special==3);
    eye[0].metadata=Metadata(VRIPC::kSceneFrame,4,530);eye[1].metadata.tick=530;d=Choose(eye,530,special);assert(!d.scene&&!d.display);
    eye[1].metadata.frameId=5;d=Choose(eye,530,special);assert(d.scene);
    eye[1].metadata=Metadata(VRIPC::kScopeFrame,6,540);d=Choose(eye,540,special);assert(d.scope&&!d.scene&&d.mono==1);
    eye[0].metadata=Metadata(VRIPC::kContextFrame,7,550);d=Choose(eye,550,special);assert(d.context&&!d.scope&&d.mono==0);
    eye[0].metadata=Metadata(VRIPC::kSceneFrame,8,560);eye[1].metadata=Metadata(VRIPC::kSceneFrame,9,565);d=Choose(eye,565,special);assert(d.scene);
    auto m=Metadata(VRIPC::kSceneFrame,10,570);assert(ValidMetadata(m));m.stride=640*3;assert(!ValidMetadata(m));m.stride=2560;
    m.headOrientation[3]=0;assert(!ValidMetadata(m));m.poseValid=VRIPC::kUiFrame;assert(ValidMetadata(m));
    const float tangents[2][4]{{1.3f,.8f,1.1f,1.2f},{.9f,1.4f,1.3f,1}};
    const auto scope=ScopeFov(tangents);assert(scope.angleLeft==-scope.angleRight&&scope.angleUp==-scope.angleDown);
    const auto rect=ScopeRect(1728,1080,{-1,1,1,-1});assert(rect.extent.width==1080&&rect.offset.x==324&&rect.extent.height==1080);
    XrView view{XR_TYPE_VIEW};view.pose=Identity();view.pose.position={-.032f,1.7f,0};view.fov={-.8f,.9f,.85f,-.9f};
    XrPosef head=Identity();head.position.y=1.7f;float offset[3]{},fov[4]{};assert(ParallelEye(head,view,offset,fov));
    assert(std::fabs(offset[0]+.032f)<1e-5f&&std::fabs(fov[0]-std::tan(.8f))<1e-5f);
    view.pose.orientation={0,.043619f,0,.999048f};assert(ParallelEye(head,view,offset,fov));
    assert(fov[0]>std::tan(.8f)&&fov[1]<std::tan(.9f));
}
void CompletedScenePairTests(){
    using namespace OpenXRPolicy;
    Eye eye[2]{{true,Metadata(VRIPC::kSceneFrame,11,100)},{true,Metadata(VRIPC::kSceneFrame,12,110)}};
    std::uint64_t special=0;auto decision=Choose(eye,115,special,true);assert(decision.scene&&!decision.pendingScenePair);
    // A next-left publication must retain both committed images AND their
    // projection poses; it must not replace just one eye or become a quad.
    OpenXRRenderer renderer;renderer.layer=OpenXRRenderer::Layer::Scene;renderer.mode="scene";
    renderer.projection.views=renderer.projectionViews;renderer.projection.viewCount=2;
    renderer.projectionViews[0].pose=Identity();renderer.projectionViews[1].pose=Identity();
    renderer.projectionViews[0].pose.position.x=-.032f;renderer.projectionViews[1].pose.position.x=.032f;
    const auto committed=renderer.Retained();CapturedEye pending[2];
    eye[0].metadata=Metadata(VRIPC::kSceneFrame,13,120);eye[0].metadata.sensorTime=2;
    eye[0].metadata.headOrientation[1]=.258819f;eye[0].metadata.headOrientation[3]=.965926f;
    decision=Choose(eye,125,special,true);assert(!decision.scene&&!decision.display&&decision.pendingScenePair);
    pending[0].policy=eye[0];pending[1].policy=eye[1];assert(renderer.Render(decision,pending));
    assert(renderer.Retained()==committed&&renderer.layer==OpenXRRenderer::Layer::Scene&&!std::strcmp(renderer.mode,"scene"));
    assert(renderer.projection.viewCount==2&&renderer.projection.views==renderer.projectionViews);
    assert(renderer.projectionViews[0].pose.position.x==-.032f&&renderer.projectionViews[1].pose.position.x==.032f);
    assert(renderer.deferredScenePairs==1&&renderer.sceneSourceUpdates==0&&!renderer.chains[0].handle&&!renderer.chains[1].handle);
    // Explicit baseline selection remains available on every runtime.
    decision=Choose(eye,125,special);assert(decision.scene&&decision.display&&!decision.pendingScenePair);
    eye[1].metadata=eye[0].metadata;eye[1].metadata.frameId=14;eye[1].metadata.tick=130;
    decision=Choose(eye,135,special,true);assert(decision.scene&&decision.display&&!decision.pendingScenePair);
    eye[0].metadata.frameId=14;decision=Choose(eye,135,special,true);assert(!decision.scene&&decision.pendingScenePair);
    // Failed capture callbacks consume IDs, so a complete pair can have gaps.
    eye[0].metadata.frameId=15;eye[1].metadata.frameId=18;decision=Choose(eye,135,special,true);assert(decision.scene);
    // The camera refreshes a pose latch after 75ms. A slow, ordered pair
    // must still advance even when its sensor times/poses legitimately differ.
    eye[0].metadata=Metadata(VRIPC::kSceneFrame,19,200);eye[0].metadata.sensorTime=3;
    eye[1].metadata=Metadata(VRIPC::kSceneFrame,22,290);eye[1].metadata.sensorTime=3.09;
    eye[1].metadata.headPosition[0]=.1f;eye[1].metadata.headOrientation[1]=.258819f;eye[1].metadata.headOrientation[3]=.965926f;
    decision=Choose(eye,295,special,true);assert(decision.scene&&decision.display&&!decision.pendingScenePair);
    // Special frames still override the pair gate and bar pre-menu eyes.
    eye[0].metadata=Metadata(VRIPC::kUiFrame,23,300);decision=Choose(eye,305,special,true);
    assert(decision.display&&!decision.scene&&!decision.pendingScenePair&&special==23);
    eye[0].metadata=Metadata(VRIPC::kSceneFrame,24,310);decision=Choose(eye,315,special,true);assert(!decision.display&&!decision.pendingScenePair);
    eye[1].metadata=Metadata(VRIPC::kScopeFrame,25,320);decision=Choose(eye,325,special,true);assert(decision.scope&&decision.display&&!decision.pendingScenePair);
    eye[0].metadata=Metadata(VRIPC::kContextFrame,26,330);decision=Choose(eye,335,special,true);assert(decision.context&&decision.display&&!decision.pendingScenePair);
    eye[0].metadata=Metadata(VRIPC::kSceneFrame,27,340);eye[1].metadata=Metadata(VRIPC::kSceneFrame,28,350);
    decision=Choose(eye,355,special,true);assert(decision.scene&&!decision.pendingScenePair);
}
void PairReaderTests(){
    VRIPCFixture fixture;CapturedEye eyes[2];std::uint64_t skips=0,bytes=0,special=0;
    auto put=[&](unsigned side,std::uint64_t id,LONG sequence,unsigned mode=VRIPC::kSceneFrame){
        auto* slot=fixture.Eye(side,640u*480*4);slot->metadata=Metadata(mode,id,100);slot->sequence=sequence;
        std::memset(slot->pixels,unsigned(id),640u*480*4);
    };
    auto read=[&](){ReadEyes(*fixture.shared,eyes,0,skips,bytes);};
    auto choose=[&](){OpenXRPolicy::Eye p[2]={eyes[0].policy,eyes[1].policy};
        return OpenXRPolicy::Choose(p,100,special,true,StableSceneRead(*fixture.shared,eyes));};
    put(0,1,2);put(1,2,2);read();assert(StableSceneRead(*fixture.shared,eyes)&&choose().scene);
    put(0,3,4);put(1,4,4);assert(eyes[1].Read(fixture.shared->eyes[1],0));
    assert(!StableSceneRead(*fixture.shared,eyes)&&choose().pendingScenePair&&!choose().display);
    read();assert(StableSceneRead(*fixture.shared,eyes)&&choose().scene);
    fixture.shared->eyes[0].sequence=5;assert(!StableSceneRead(*fixture.shared,eyes));
    fixture.shared->eyes[0].sequence=4;fixture.shared->eyes[0].transportEpoch=1;
    assert(!StableSceneRead(*fixture.shared,eyes));
    fixture.shared->eyes[0].transportEpoch=0;
    assert(StableSceneRead(*fixture.shared,eyes)&&choose().scene);
    // Cache reset cannot discard or mutate an already committed XR layer.
    OpenXRRenderer renderer;renderer.layer=OpenXRRenderer::Layer::Scene;renderer.mode="scene";
    renderer.projection.views=renderer.projectionViews;renderer.projection.viewCount=2;
    renderer.projectionViews[0].pose=OpenXRPolicy::Identity();renderer.projectionViews[0].pose.position.x=-.032f;
    const auto retained=renderer.Retained();
    fixture.shared->eyes[0].transportEpoch=fixture.shared->eyes[1].transportEpoch=1;
    fixture.shared->eyes[0].sequence=6;fixture.shared->eyes[1].sequence=0;read();
    auto decision=choose();assert(!decision.display&&renderer.Render(decision,eyes)&&renderer.Retained()==retained);
    assert(renderer.projectionViews[0].pose.position.x==-.032f);
    put(1,6,6);read();assert(choose().scene&&StableSceneRead(*fixture.shared,eyes));

    const auto left=ScenePair::Stamp+8;
    put(0,left,8);put(1,left+1,8);read();assert(choose().scene);
    put(0,left+2,10);put(1,left+3,10);
    assert(choose().scene&&eyes[0].policy.metadata.frameId==left&&eyes[1].policy.metadata.frameId==left+1);
    LONG sequence=10;
    for(const auto specialMode:{VRIPC::kUiFrame,VRIPC::kScopeFrame,VRIPC::kContextFrame}){
        put(1,left+4,sequence+=2,specialMode);
        assert(choose().pendingScenePair);
        put(1,left+3,sequence+=2);
        assert(choose().scene);
    }
    fixture.shared->eyes[1].sequence=sequence+1;
    assert(!StableSceneRead(*fixture.shared,eyes));
    fixture.shared->eyes[1].sequence=sequence;
    fixture.shared->eyes[1].transportEpoch=2;
    assert(!StableSceneRead(*fixture.shared,eyes));
    fixture.shared->eyes[1].transportEpoch=1;
    assert(eyes[1].Read(fixture.shared->eyes[1],0));
    assert(choose().pendingScenePair);
    read();assert(choose().scene);
}
void GPUScenePreviewTests(){
    VRIPCFixture fixture;auto& shared=*fixture.shared;
    const auto left=ScenePair::Stamp+8;
    auto put=[&](unsigned i,LONG sequence,unsigned slot,std::uint64_t id){
        auto& eye=shared.eyes[i];
        eye.sequence=sequence;eye.transport=VRIPC::kGPU;eye.transportEpoch=1;eye.gpuSlot=slot;
        eye.metadata=Metadata(VRIPC::kSceneFrame,id,100);
    };
    GPUSceneSource source[2]{};
    put(0,2,0,left);put(1,2,1,left+1);
    assert(PreviewGPUScenePair(shared,100,source));
    put(0,4,2,left+2);put(1,4,3,left+3);
    assert(source[0].sequence==2&&source[0].slot==0&&source[0].metadata.frameId==left);
    assert(source[1].sequence==2&&source[1].slot==1&&source[1].metadata.frameId==left+1);
    assert(!PreviewGPUScenePair(shared,101,source));
    shared.eyes[1].metadata.frameId=left+5;assert(!PreviewGPUScenePair(shared,100,source));
    shared.eyes[1].metadata.frameId=left+3;
    shared.eyes[1].sequence=5;assert(!PreviewGPUScenePair(shared,100,source));
    shared.eyes[1].sequence=6;
    shared.eyes[1].transportEpoch=2;assert(!PreviewGPUScenePair(shared,100,source));
    shared.eyes[1].transportEpoch=1;
    shared.eyes[1].gpuSlot=2;assert(!PreviewGPUScenePair(shared,100,source));
    shared.eyes[1].gpuSlot=3;
    shared.eyes[1].transport=VRIPC::kCPU;assert(!PreviewGPUScenePair(shared,100,source));
    shared.eyes[1].transport=VRIPC::kGPU;
    shared.eyes[1].metadata.poseValid=VRIPC::kScopeFrame;assert(!PreviewGPUScenePair(shared,100,source));
    shared.eyes[1].metadata.poseValid=VRIPC::kSceneFrame;
    assert(PreviewGPUScenePair(shared,100,source));
}
void GPUInFlightPairTest(){
    using namespace GPUFrame;
    Slot slots[2]{};
    for(unsigned eye=0;eye<2;++eye){
        auto& slot=slots[eye];
        slot.state=Ready;slot.generation=4;slot.transportEpoch=7;slot.eyeMask=1u<<eye;
        slot.value=20+eye;slot.metadata=Metadata(VRIPC::kSceneFrame,ScenePair::Stamp+8+eye,100);
    }
    {
        Consumer::On12Claim left,right;
        assert(Consumer::ClaimOn12(slots[0],4,0,7,slots[0].metadata,20,left));
        assert(!Consumer::ClaimOn12(slots[1],4,1,7,slots[1].metadata,20,right));
    }
    assert(slots[0].state==Ready&&slots[1].state==Ready);
    {
        Consumer::On12Claim left,right;
        assert(Consumer::ClaimOn12(slots[0],4,0,7,slots[0].metadata,21,left));
        assert(Consumer::ClaimOn12(slots[1],4,1,7,slots[1].metadata,21,right));
        assert(slots[0].state==Reading&&slots[1].state==Reading);
    }
    assert(slots[0].state==Ready&&slots[1].state==Ready);
}
void ReaderTests(){
    VRIPCFixture fixture;auto* shared=fixture.Eye(0,640u*480*4);CapturedEye captured;shared->metadata=Metadata(VRIPC::kUiFrame,1,700);
    shared->sequence=2;std::memset(shared->pixels,0x72,shared->metadata.stride*shared->metadata.height);
    assert(captured.Read(*shared,700)&&captured.pixels.back()==0x72);assert(!captured.Read(*shared,0));
    shared->sequence=3;shared->pixels[0]=1;assert(!captured.Read(*shared,0)&&captured.pixels[0]==0x72);
    shared->sequence=4;assert(!captured.Read(*shared,701));assert(captured.Read(*shared,700)&&captured.pixels[0]==1);
    shared=fixture.Eye(0,3840u*2160*4);shared->metadata.width=3840;shared->metadata.height=2160;shared->metadata.stride=3840*4;
    std::memset(shared->pixels,0x39,3840u*2160*4);shared->sequence=6;
    assert(captured.Read(*shared,700)&&captured.pixels.size()==3840u*2160*4&&captured.pixels.back()==0x39);
    shared->metadata.width=VRIPC::kMaxWidth+1;shared->sequence=8;assert(!captured.Read(*shared,0));
    // GPU metadata can exist without committed CPU pixels. Reject before any
    // pixel access when no compatible GPU consumer owns the source.
    VRIPCFixture gpuOnly;auto& gpuEye=gpuOnly.shared->eyes[0];gpuEye.sequence=2;gpuEye.transport=VRIPC::kGPU;
    gpuEye.metadata=Metadata(VRIPC::kUiFrame,1,700);gpuEye.metadata.width=3840;gpuEye.metadata.height=2160;gpuEye.metadata.stride=3840*4;
    CapturedEye empty;assert(!empty.Read(gpuEye,0)&&empty.pixels.empty());
}
void MonoReaderTests(){
    VRIPCFixture fixture;CapturedEye eyes[2];std::uint64_t skips=0,bytes=0,special=0;
    auto put=[&](unsigned side,unsigned tag,std::uint64_t id,LONG sequence,unsigned color){
        auto* slot=fixture.Eye(side,640u*480*4);slot->metadata=Metadata(tag,id,100);slot->sequence=sequence;
        std::memset(slot->pixels,color,640u*480*4);
    };
    auto read=[&](){ReadEyes(*fixture.shared,eyes,0,skips,bytes);};
    auto choose=[&](){OpenXRPolicy::Eye p[2]{eyes[0].policy,eyes[1].policy};return OpenXRPolicy::Choose(p,100,special,true);};
    put(0,VRIPC::kSceneFrame,1,2,11);put(1,VRIPC::kSceneFrame,2,2,22);read();assert(choose().scene&&skips==0);
    put(1,VRIPC::kScopeFrame,3,4,33);read();assert(choose().scope&&choose().mono==1);
    // The omitted slot still owns an older scope. It must not cover the new UI
    // or reappear while the returning right scene frame is being written.
    put(0,VRIPC::kUiFrame,4,4,44);put(1,VRIPC::kUiFrame,4,6,44);read();
    assert(!eyes[1].policy.available&&eyes[1].pixels.front()==33&&skips==1&&bytes==640u*480*4);
    assert(choose().display&&!choose().scope&&choose().mono==0);read();assert(skips==1);
    put(0,VRIPC::kSceneFrame,5,6,55);fixture.shared->eyes[1].sequence=7;read();assert(!choose().display);
    put(1,VRIPC::kSceneFrame,6,8,66);read();assert(choose().scene&&eyes[1].pixels.back()==66);
    for(auto tag:{VRIPC::kUiFrame,VRIPC::kContextFrame,VRIPC::kScopeFrame}){
        const auto before=skips;put(0,tag,10+tag,10+tag*2,77);put(1,tag,10+tag,20+tag*2,77);read();
        assert(skips==before+1&&choose().display&&choose().mono==0);read();assert(skips==before+1);
    }
    // Matching sequence/id alone cannot suppress a different image layout or
    // pose. A pending producer write is also never treated as a duplicate.
    const auto owned=eyes[0].policy.metadata;auto& candidate=fixture.shared->eyes[1];
    assert(MonoFrameRead::Duplicate(candidate,owned,true));
    candidate.metadata.headPosition[0]=1;assert(!MonoFrameRead::Duplicate(candidate,owned,true));candidate.metadata=owned;
    candidate.metadata.width=320;assert(!MonoFrameRead::Duplicate(candidate,owned,true));candidate.metadata=owned;
    candidate.metadata.frameId++;assert(!MonoFrameRead::Duplicate(candidate,owned,true));candidate.metadata=owned;
    candidate.sequence|=1;assert(!MonoFrameRead::Duplicate(candidate,owned,true));
    assert(!MonoFrameRead::Duplicate(candidate,owned,false));
    // A previously accepted right frame can become visible again without a
    // pixel copy once it no longer duplicates the left frame.
    candidate.sequence=40;candidate.metadata=Metadata(VRIPC::kUiFrame,40,100);read();assert(eyes[1].policy.available);
    put(0,VRIPC::kUiFrame,40,42,88);read();assert(!eyes[1].policy.available);
    put(0,VRIPC::kSceneFrame,41,44,99);read();assert(eyes[1].policy.available&&choose().mono==1);
}
void MonoLeaseReleaseTests(){
    // Exercise actual ReadEyes with direct-lease ownership and real interlocked
    // slot states. Pixel upload is covered by the native GPU-ring oracle; no
    // graphics API dereferences these alias pointers in this cached-read test.
    auto section=std::make_shared<GPUFrame::Section>();
    section->mapping.p=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(GPUFrame::Shared),nullptr);
    assert(section->mapping.p);
    section->shared=static_cast<GPUFrame::Shared*>(MapViewOfFile(section->mapping.p,FILE_MAP_ALL_ACCESS,0,0,sizeof(GPUFrame::Shared)));
    assert(section->shared);
    auto lease=[&](unsigned slot){
        auto value=std::make_shared<GPUFrame::ImageLease>();value->section=section;value->slotIndex=slot;value->generation=1;
        section->shared->slots[slot].generation=1;InterlockedExchange(&section->shared->slots[slot].state,GPUFrame::Reading);return value;
    };
    VRIPCFixture fixture;CapturedEye eyes[2];std::uint64_t skipped=0,bytes=0;
    for(auto& source:fixture.shared->eyes){source.sequence=4;source.transport=VRIPC::kGPU;source.metadata=Metadata(VRIPC::kUiFrame,2,100);}
    eyes[0].sequence=4;eyes[0].policy={true,fixture.shared->eyes[0].metadata};
    auto left=lease(1);eyes[0].gpuTexture={left,reinterpret_cast<ID3D11Texture2D*>(std::uintptr_t(1))};eyes[0].gpuLease=std::move(left);
    eyes[1].sequence=2;eyes[1].policy={true,Metadata(VRIPC::kUiFrame,1,100)};eyes[1].pixels={0x77};
    auto right=lease(0);std::weak_ptr<GPUFrame::ImageLease> old=right;
    eyes[1].gpuTexture={right,reinterpret_cast<ID3D11Texture2D*>(std::uintptr_t(1))};eyes[1].gpuLease=std::move(right);
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);
    assert(!eyes[1].policy.available&&eyes[1].sequence==0&&!eyes[1].gpuTexture&&!eyes[1].gpuLease&&old.expired());
    assert(eyes[1].policy.metadata.frameId==1&&eyes[1].pixels.front()==0x77&&skipped==1);
    assert(GPUFrame::Atomic(section->shared->slots[0].state)==GPUFrame::Ready&&GPUFrame::Atomic(section->shared->slots[1].state)==GPUFrame::Reading);
    assert(InterlockedCompareExchange(&section->shared->slots[0].state,GPUFrame::Writing,GPUFrame::Ready)==GPUFrame::Ready);
    InterlockedExchange(&section->shared->slots[0].state,GPUFrame::Ready);
    const auto avoided=bytes;ReadEyes(*fixture.shared,eyes,0,skipped,bytes);assert(skipped==1&&bytes==avoided);
    // Clearing a GPU identity must also remain idempotent if the right cache
    // had already read this exact publication before it became a duplicate.
    eyes[1].sequence=4;eyes[1].policy={true,fixture.shared->eyes[1].metadata};eyes[1].duplicateSequence=0;
    right=lease(0);eyes[1].gpuTexture={right,reinterpret_cast<ID3D11Texture2D*>(std::uintptr_t(1))};eyes[1].gpuLease=std::move(right);
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);assert(eyes[1].sequence==0&&eyes[1].duplicateSequence==4&&skipped==1);
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);assert(skipped==1&&bytes==avoided);
    // If the cached left is OLD and right already owns the NEW mono image,
    // duplicate omission alone cannot break the two-slot ownership cycle.
    eyes[0]={};eyes[1]={};
    for(auto& source:fixture.shared->eyes){source.sequence=6;source.transport=VRIPC::kGPU;
        source.gpuSlot=1;source.metadata=Metadata(VRIPC::kUiFrame,3,100);}
    eyes[0].sequence=2;eyes[0].policy={true,Metadata(VRIPC::kUiFrame,1,100)};
    left=lease(0);std::weak_ptr<GPUFrame::ImageLease> prior=left;
    eyes[0].gpuTexture={left,reinterpret_cast<ID3D11Texture2D*>(std::uintptr_t(1))};eyes[0].gpuLease=std::move(left);
    eyes[1].sequence=4;eyes[1].policy={true,Metadata(VRIPC::kUiFrame,2,100)};
    right=lease(1);std::weak_ptr<GPUFrame::ImageLease> newer=right;
    eyes[1].gpuTexture={right,reinterpret_cast<ID3D11Texture2D*>(std::uintptr_t(2))};eyes[1].gpuLease=std::move(right);
    fixture.shared->eyes[1].sequence=4;fixture.shared->eyes[1].metadata=eyes[1].policy.metadata;
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);
    assert(eyes[0].policy.metadata.frameId==1&&!prior.expired()); // Different metadata cannot alias.
    fixture.shared->eyes[0].metadata=eyes[1].policy.metadata;fixture.shared->eyes[0].gpuSlot=0;
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);
    assert(eyes[0].policy.metadata.frameId==1&&!prior.expired()); // Nor can a different GPU slot.
    fixture.shared->eyes[0].gpuSlot=1;fixture.shared->eyes[0].sequence=7;
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);
    assert(eyes[0].policy.metadata.frameId==1&&!prior.expired()); // An in-progress publication must wait.
    fixture.shared->eyes[0].sequence=6;
    ReadEyes(*fixture.shared,eyes,0,skipped,bytes);
    assert(eyes[0].policy.metadata.frameId==2&&eyes[0].sequence==6&&eyes[0].gpuLease==newer.lock()&&prior.expired());
    assert(eyes[0].gpuTexture.get()==reinterpret_cast<ID3D11Texture2D*>(std::uintptr_t(2)));
    assert(!eyes[1].policy.available&&eyes[1].sequence==0&&!eyes[1].gpuLease&&!eyes[1].gpuTexture);
    assert(GPUFrame::Atomic(section->shared->slots[0].state)==GPUFrame::Ready&&
        GPUFrame::Atomic(section->shared->slots[1].state)==GPUFrame::Reading);
    assert(InterlockedCompareExchange(&section->shared->slots[0].state,GPUFrame::Writing,GPUFrame::Ready)==GPUFrame::Ready);
}
void LifecycleTests(){
    {OpenXRRenderer initial;initial.api.PollEvent=Poll;initial.session=reinterpret_cast<XrSession>(1);
        initial.worldReference.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_STAGE;referenceChange=true;
        assert(initial.Events()&&initial.earliestCalibrationTime==0); // Ignore an unrelated LOCAL change.
        initial.worldReference.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;referenceChange=true;
        assert(initial.Events()&&!initial.quit&&initial.earliestCalibrationTime==987654321);initial.session=XR_NULL_HANDLE;}
    OpenXRRenderer renderer;renderer.api.WaitFrame=Wait;renderer.api.BeginFrame=Begin;renderer.api.EndFrame=End;
    bool shouldRender=true;assert(renderer.Begin(shouldRender)&&!shouldRender&&renderer.frameBegun&&waits==1&&begins==1);
    assert(renderer.End(nullptr)&&!renderer.frameBegun&&ends==1);assert(!renderer.End(nullptr));
    assert(renderer.submitted==0); // An empty pacing frame cannot claim headset output.
    waitResult=XR_ERROR_SESSION_LOST;assert(!renderer.Begin(shouldRender)&&begins==1&&ends==1);waitResult=XR_SUCCESS;
    beginResult=XR_ERROR_SESSION_NOT_RUNNING;assert(!renderer.Begin(shouldRender)&&!renderer.frameBegun&&begins==2);beginResult=XR_SUCCESS;
    expectedLayers=1;assert(renderer.Begin(shouldRender));assert(renderer.End(reinterpret_cast<const XrCompositionLayerBaseHeader*>(&renderer.quad))&&renderer.submitted==1);expectedLayers=0;
    renderer.api.PollEvent=Poll;renderer.api.BeginSession=BeginSession;renderer.api.EndSession=EndSession;renderer.session=reinterpret_cast<XrSession>(1);
    events={XR_SESSION_STATE_READY,XR_SESSION_STATE_FOCUSED};assert(renderer.Events()&&renderer.running&&sessionBegins==1&&renderer.state==XR_SESSION_STATE_FOCUSED);
    renderer.configured=renderer.everConfigured=true;events={XR_SESSION_STATE_STOPPING};assert(renderer.Events()&&!renderer.running&&!renderer.configured&&sessionEnds==1&&renderer.originEpoch==1);
    assert(renderer.submitted==0&&renderer.layer==OpenXRRenderer::Layer::None);
    renderer.worldReference.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
    renderer.worldReference.poseInReferenceSpace=OpenXRPolicy::Identity();
    renderer.worldReference.poseInReferenceSpace.position.y=-1.7f;
    renderer.api.CreateReferenceSpace=ReferenceFixture::Create;renderer.api.DestroySpace=ReferenceFixture::Destroy;
    renderer.world=reinterpret_cast<XrSpace>(42);
    renderer.projection.space=renderer.quad.space=renderer.world;
    renderer.layer=OpenXRRenderer::Layer::Scene;renderer.configured=true;
    referenceChange=true;assert(renderer.Events()&&renderer.referenceChanges.size()==1&&renderer.configured);
    // The runtime supplies the new natural origin relative to the old one.
    // Use a nontrivial rotation and translation to catch offset order errors.
    auto& origin=renderer.referenceChanges.front();
    origin.poseValid=XR_TRUE;origin.poseInPreviousSpace={{0,.70710678f,0,.70710678f},{1,.5f,2}};
    const auto transform=origin.poseInPreviousSpace;
    renderer.displayTime=origin.changeTime-1;
    const auto oldWorld=renderer.world;
    assert(renderer.ApplyReferenceChanges()&&renderer.world==oldWorld&&renderer.referenceChanges.size()==1);
    ++renderer.displayTime;assert(renderer.ApplyReferenceChanges()&&renderer.world!=oldWorld&&renderer.referenceChanges.empty());
    const auto offset=OpenXRPolicy::Rotate(transform.orientation,renderer.worldReference.poseInReferenceSpace.position);
    assert(std::fabs(offset.x+1)<.0001f&&std::fabs(offset.y+2.2f)<.0001f&&std::fabs(offset.z+2)<.0001f);
    assert(renderer.projection.space==renderer.world&&renderer.quad.space==renderer.world&&renderer.configured&&renderer.Retained());
    referenceChange=true;assert(renderer.Events()&&renderer.referenceChanges.size()==1);
    ReferenceFixture::boundary=renderer.referenceChanges.front().changeTime;
    ReferenceFixture::headBefore={{0,0,0,1},{.2f,1.7f,.4f}};
    ReferenceFixture::headAfter={{0,.70710678f,0,.70710678f},{1.4f,1.9f,-.2f}};
    renderer.lastWorldHead=ReferenceFixture::headBefore;
    renderer.lastWorldHeadTime=ReferenceFixture::boundary-10000000;
    renderer.api.LocateSpace=ReferenceFixture::LocateBoundary;
    renderer.displayTime=ReferenceFixture::boundary+10000000;
    const auto previous=renderer.worldReference.poseInReferenceSpace;
    assert(renderer.ApplyReferenceChanges()&&renderer.configured&&renderer.Retained());
    const auto corrected=OpenXRPolicy::RebaseOffset(renderer.worldReference.poseInReferenceSpace,previous);
    const auto repeated=OpenXRPolicy::Rotate(corrected.orientation,ReferenceFixture::headBefore.position);
    const auto after=ReferenceFixture::headAfter.position;
    assert(std::fabs(repeated.x+corrected.position.x-after.x)<.0001f&&
           std::fabs(repeated.y+corrected.position.y-after.y)<.0001f&&
           std::fabs(repeated.z+corrected.position.z-after.z)<.0001f);
    referenceChange=true;assert(renderer.Events()&&renderer.referenceChanges.size()==1);
    renderer.lastWorldHeadTime=ReferenceFixture::boundary-200000000;
    assert(!renderer.ApplyReferenceChanges()&&renderer.error==VRIPC::kOpenXRRebaseRequired);
    events={XR_SESSION_STATE_READY,XR_SESSION_STATE_EXITING};assert(renderer.Events()&&renderer.quit&&sessionBegins==2);
    renderer.api.CreateSwapchain=CreateChain;renderer.api.DestroySwapchain=DestroyChain;renderer.api.EnumerateSwapchainImages=Images;renderer.format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    assert(renderer.EnsureChains(640,480)&&created==2&&destroyed==0);assert(renderer.EnsureChains(640,480)&&created==2);
    assert(renderer.EnsureChains(1280,720)&&created==4&&destroyed==2);assert(!renderer.EnsureChains(10000,720)&&created==4);
    renderer.CloseChains();assert(destroyed==4);
    renderer.api.GetActionStateFloat=FloatState;renderer.api.GetActionStateBoolean=BoolState;
    assert(renderer.Float(XR_NULL_HANDLE,0)==1&&!renderer.Boolean(XR_NULL_HANDLE,0));
    renderer.session=XR_NULL_HANDLE;
}
namespace UploadFixture {
struct Images {ID3D11Texture2D* texture[3]{};unsigned next=0,last=0;};
std::map<XrSwapchain,Images> images;ID3D11Device* device=nullptr;
unsigned created=0,acquired=0,waited=0,released=0;XrResult releaseResult=XR_SUCCESS;
XrResult XRAPI_PTR Create(XrSession,const XrSwapchainCreateInfo* info,XrSwapchain* chain){
    *chain=reinterpret_cast<XrSwapchain>(static_cast<std::uintptr_t>(++created));auto& set=images[*chain];
    D3D11_TEXTURE2D_DESC desc{};desc.Width=info->width;desc.Height=info->height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=static_cast<DXGI_FORMAT>(info->format);desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    for(auto& texture:set.texture)assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&texture)));return XR_SUCCESS;
}
XrResult XRAPI_PTR Destroy(XrSwapchain chain){for(auto& texture:images.at(chain).texture)Release(texture);images.erase(chain);return XR_SUCCESS;}
XrResult XRAPI_PTR Enumerate(XrSwapchain chain,std::uint32_t capacity,std::uint32_t* count,XrSwapchainImageBaseHeader* output){
    *count=3;if(capacity){assert(capacity==3);auto* result=reinterpret_cast<XrSwapchainImageD3D11KHR*>(output);
        for(unsigned i=0;i<3;++i)result[i].texture=images.at(chain).texture[i];}return XR_SUCCESS;
}
XrResult XRAPI_PTR Acquire(XrSwapchain chain,const XrSwapchainImageAcquireInfo*,std::uint32_t* index){++acquired;auto& set=images.at(chain);*index=set.next;set.next=(set.next+1)%3;return XR_SUCCESS;}
XrResult XRAPI_PTR Wait(XrSwapchain,const XrSwapchainImageWaitInfo*){++waited;return XR_SUCCESS;}
XrResult XRAPI_PTR ReleaseImage(XrSwapchain chain,const XrSwapchainImageReleaseInfo*){++released;auto& set=images.at(chain);set.last=(set.next+2)%3;return releaseResult;}
void Pixels(OpenXRRenderer& renderer,unsigned eye,std::uint32_t expected){
    auto& set=images.at(renderer.chains[eye].handle);auto* texture=set.texture[set.last];D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;ID3D11Texture2D* staging=nullptr;
    assert(SUCCEEDED(renderer.device->CreateTexture2D(&desc,nullptr,&staging)));renderer.context->CopyResource(staging,texture);
    D3D11_MAPPED_SUBRESOURCE map{};assert(SUCCEEDED(renderer.context->Map(staging,0,D3D11_MAP_READ,0,&map)));
    for(unsigned y=0;y<desc.Height;++y)for(unsigned x=0;x<desc.Width;++x){
        auto pixel=reinterpret_cast<const std::uint32_t*>(static_cast<const unsigned char*>(map.pData)+y*map.RowPitch)[x];
        if(renderer.rgba)pixel=(pixel&0xff00ff00)|((pixel&0xff)<<16)|((pixel>>16)&0xff);
        assert(pixel==expected);
    }
    renderer.context->Unmap(staging,0);Release(staging);
}
void SrgbFormatTests(){
    assert(SelectSwapchainFormat({DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB})==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    assert(SelectSwapchainFormat({DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB})==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    assert(SelectSwapchainFormat({DXGI_FORMAT_R8G8B8A8_UNORM})==DXGI_FORMAT_R8G8B8A8_UNORM&&!SelectSwapchainFormat({DXGI_FORMAT_R16_FLOAT}));
    OpenXRRenderer renderer;D3D_FEATURE_LEVEL feature{};
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&renderer.device,&feature,&renderer.context)));
    UploadFixture::device=renderer.device;renderer.sourcePid=123;
    renderer.format=SelectSwapchainFormat({DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB});renderer.rgba=true;
    assert(SrgbFormat(renderer.format));
    renderer.api.CreateSwapchain=UploadFixture::Create;renderer.api.DestroySwapchain=UploadFixture::Destroy;renderer.api.EnumerateSwapchainImages=UploadFixture::Enumerate;
    renderer.api.AcquireSwapchainImage=UploadFixture::Acquire;renderer.api.WaitSwapchainImage=UploadFixture::Wait;renderer.api.ReleaseSwapchainImage=UploadFixture::ReleaseImage;
    assert(renderer.EnsureChains(16,16));CapturedEye source;source.sequence=2;source.policy={true,Metadata(VRIPC::kUiFrame,1,100)};
    source.policy.metadata.width=source.policy.metadata.height=16;source.policy.metadata.stride=64;source.pixels.resize(16*16*4);
    const std::uint32_t pixel=0xff406080;for(std::size_t i=0;i<source.pixels.size();i+=4)std::memcpy(source.pixels.data()+i,&pixel,4);
    assert(renderer.Upload(0,source,0));UploadFixture::Pixels(renderer,0,pixel);renderer.CloseChains();
    // If a runtime offers only linear UNORM, encoded 64/96/128 must become
    // linear 13/30/55. Copying the original bytes produces a white veil.
    for(auto format:{DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM}){
        renderer.format=format;renderer.rgba=format==DXGI_FORMAT_R8G8B8A8_UNORM;source.sequence+=2;
        assert(renderer.EnsureChains(16,16)&&renderer.Upload(0,source,0));
        UploadFixture::Pixels(renderer,0,0xff0d1e37);renderer.CloseChains();
    }
    UploadFixture::device=nullptr;
}
}
void RecordingReadbackTests(){
    OpenXRRenderer renderer;D3D_FEATURE_LEVEL feature{};
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&renderer.device,&feature,&renderer.context)));
    const DWORD pid=GetCurrentProcessId();
    wchar_t name[100]{};
    VRRecording::MappingName(name,std::size(name),pid);
    VRRecording::Capture capture(pid);
    unsigned requestedEye=2;
    VRRecording::Eye eye{};
    const auto tick=[&]{
        capture.Tick(renderer.device,renderer.context,GetTickCount(),[&](unsigned index){
            requestedEye=index;return eye;
        });
    };
    tick();
    assert(requestedEye==2&&!OpenFileMappingW(FILE_MAP_READ,FALSE,name));
    const HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(VRRecording::Shared),name);
    assert(mapping&&GetLastError()!=ERROR_ALREADY_EXISTS);
    auto* shared=static_cast<VRRecording::Shared*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(VRRecording::Shared)));
    assert(shared);
    shared->magic=VRRecording::Magic;
    shared->version=VRRecording::Version;
    shared->bytes=sizeof(*shared);
    shared->gamePid=pid;
    shared->request={2,41,1,30,GetTickCount()};
    // The first poll deliberately found no client.
    Sleep(260);
    tick();
    assert(requestedEye==1&&shared->response.session==41&&shared->response.width==0);
    assert(!VRIPC::RecorderActive(pid));
    constexpr unsigned width=9,height=5;
    constexpr std::uint32_t colour=0xff2468a0;
    std::array<std::uint32_t,width*height> pixels;
    pixels.fill(colour);
    D3D11_TEXTURE2D_DESC desc{width,height,1,1,DXGI_FORMAT_B8G8R8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,0,0,0};
    const D3D11_SUBRESOURCE_DATA initial{pixels.data(),width*4,0};
    GPUFrame::Object<ID3D11Texture2D> texture;
    assert(SUCCEEDED(renderer.device->CreateTexture2D(&desc,&initial,texture.Put())));
    eye.metadata=Metadata(VRIPC::kSceneFrame,13,GetTickCount());
    eye.metadata.width=width;eye.metadata.height=height;eye.metadata.stride=width*4;
    eye.texture=texture.p;
    tick();
    assert(!shared->response.width); // A new GPU copy cannot block for its pixels.
    renderer.context->Flush();
    const auto deadline=GetTickCount()+1000;
    while(!shared->response.width&&static_cast<LONG>(deadline-GetTickCount())>0){Sleep(1);tick();}
    assert(shared->response.width==width&&shared->response.height==height&&shared->response.stride==width*4);
    assert(!std::memcmp(shared->pixels,pixels.data(),width*height*4));
    const auto last=shared->response.sequence;
    shared->request={4,42,0,30,GetTickCount()};
    eye={};tick();
    assert(requestedEye==0&&shared->response.sequence!=last&&shared->response.session==42&&!shared->response.width);
    shared->request={6,42,0,30,0};tick();
    UnmapViewOfFile(shared);CloseHandle(mapping);
    assert(!OpenFileMappingW(FILE_MAP_READ,FALSE,name));
}
void UploadReuseTests(){
    OpenXRUpload::LastReleased cache;OpenXRUpload::Content unknown{};assert(cache.NeedsUpload(unknown,true));cache.Uploaded(unknown);assert(cache.NeedsUpload(unknown,true));
    OpenXRRenderer renderer;D3D_FEATURE_LEVEL feature{};assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&renderer.device,&feature,&renderer.context)));
    UploadFixture::device=renderer.device;renderer.sourcePid=123;renderer.originEpoch=1;renderer.format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    renderer.api.CreateSwapchain=UploadFixture::Create;renderer.api.DestroySwapchain=UploadFixture::Destroy;renderer.api.EnumerateSwapchainImages=UploadFixture::Enumerate;
    renderer.api.AcquireSwapchainImage=UploadFixture::Acquire;renderer.api.WaitSwapchainImage=UploadFixture::Wait;renderer.api.ReleaseSwapchainImage=UploadFixture::ReleaseImage;
    renderer.api.WaitFrame=Wait;renderer.api.BeginFrame=Begin;renderer.api.EndFrame=End;
    for(auto& fov:renderer.eyeFov)for(auto& tangent:fov)tangent=1;
    CapturedEye eyes[2];
    auto fill=[&](unsigned eye,unsigned width,unsigned height,std::uint64_t frame,std::uint32_t color){
        auto& source=eyes[eye];source.sequence+=2;source.policy={true,Metadata(VRIPC::kSceneFrame,frame,100)};
        auto& m=source.policy.metadata;m.width=width;m.height=height;m.stride=width*4;source.pixels.resize(width*height*4);
        for(std::size_t i=0;i<source.pixels.size();i+=4)std::memcpy(source.pixels.data()+i,&color,4);
    };
    fill(0,16,16,1,0xff113355);fill(1,16,16,2,0xff7799bb);
    OpenXRPolicy::Decision scene;scene.scene=scene.display=true;
    const auto oldWaits=waits,oldBegins=begins,oldEnds=ends;expectedLayers=1;render=true;
    auto frame=[&](const OpenXRPolicy::Decision& decision){bool visible=false;assert(renderer.Begin(visible)&&visible);assert(renderer.Render(decision,eyes));assert(renderer.End(renderer.Retained()));};
    frame(scene);assert(renderer.uploadCalls==2&&renderer.skippedUploads==0&&UploadFixture::acquired==2&&UploadFixture::released==2);
    UploadFixture::Pixels(renderer,0,0xff113355);UploadFixture::Pixels(renderer,1,0xff7799bb);
    frame(scene);assert(renderer.uploadCalls==2&&renderer.skippedUploads==2&&UploadFixture::acquired==2&&UploadFixture::waited==2&&UploadFixture::released==2);
    fill(0,16,16,3,0xff224466);frame(scene);assert(renderer.uploadCalls==3&&renderer.skippedUploads==3);
    UploadFixture::Pixels(renderer,0,0xff224466);UploadFixture::Pixels(renderer,1,0xff7799bb);
    // A new projection pose/FOV does not require changing the retained pixels.
    eyes[0].policy.metadata.headPosition[0]=.4f;eyes[0].policy.metadata.fov[0]=1.5f;frame(scene);
    assert(renderer.uploadCalls==3&&renderer.projectionViews[0].pose.position.x==.4f&&renderer.projectionViews[0].fov.angleLeft== -std::atan(1.5f));
    assert(waits==oldWaits+4&&begins==oldBegins+4&&ends==oldEnds+4&&renderer.submitted==4);
    OpenXRPolicy::Decision scope;scope.scope=scope.display=true;scope.mono=0;frame(scope);
    assert(renderer.uploadCalls==4);UploadFixture::Pixels(renderer,1,0xff224466);
    frame(scene);assert(renderer.uploadCalls==5);UploadFixture::Pixels(renderer,1,0xff7799bb);
    OpenXRPolicy::Decision mono;mono.display=true;mono.mono=1;renderer.panelWidth=2.4f;renderer.panelDistance=3;frame(mono);
    assert(renderer.uploadCalls==5&&renderer.layer==OpenXRRenderer::Layer::Quad&&renderer.quad.pose.position.z==-3&&renderer.quad.size.width==2.4f);
    frame(scene);assert(renderer.uploadCalls==5&&renderer.layer==OpenXRRenderer::Layer::Scene);
    // Copying right-eye scope into the left chain cannot alias its old left image.
    scope.mono=1;frame(scope);assert(renderer.uploadCalls==6);UploadFixture::Pixels(renderer,0,0xff7799bb);
    frame(scene);assert(renderer.uploadCalls==7);UploadFixture::Pixels(renderer,0,0xff224466);
    renderer.skipUnchangedUploads=false;frame(scene);assert(renderer.uploadCalls==9);
    UploadFixture::Pixels(renderer,0,0xff224466);UploadFixture::Pixels(renderer,1,0xff7799bb);
    renderer.skipUnchangedUploads=true;frame(scene);assert(renderer.uploadCalls==9);
    ++renderer.originEpoch;frame(scene);assert(renderer.uploadCalls==11);
    ++renderer.sourcePid;frame(scene);assert(renderer.uploadCalls==13);
    fill(0,32,16,4,0xff335577);fill(1,32,16,5,0xff88aacc);frame(scene);
    assert(renderer.uploadCalls==15&&UploadFixture::created==4);UploadFixture::Pixels(renderer,0,0xff335577);UploadFixture::Pixels(renderer,1,0xff88aacc);
    renderer.CloseChains();frame(scene);assert(renderer.uploadCalls==17&&UploadFixture::created==6);
    // A failed release must not cache the frame as successfully delivered.
    fill(0,32,16,6,0xff446688);UploadFixture::releaseResult=XR_ERROR_RUNTIME_FAILURE;
    assert(!renderer.Upload(0,eyes[0],0)&&!renderer.chains[0].uploaded.valid&&renderer.uploadCalls==17);
    UploadFixture::releaseResult=XR_SUCCESS;assert(renderer.Upload(0,eyes[0],0)&&renderer.uploadCalls==18);UploadFixture::Pixels(renderer,0,0xff446688);
    // Unknown identity is never eligible for reuse, even with identical metadata.
    eyes[0].sequence=0;assert(renderer.Upload(0,eyes[0],0)&&renderer.Upload(0,eyes[0],0)&&renderer.uploadCalls==20);
    assert(renderer.uploadedBytes>0&&renderer.uploadTotalMs>0&&renderer.uploadMaxMs>0);
    renderer.CloseChains();UploadFixture::device=nullptr;expectedLayers=0;render=false;
}
void PublisherTests(){
    const DWORD gamePid=GetCurrentProcessId();TrackingPublisher first;assert(first.Open(gamePid)&&first.Owned());
    Hands::TrackingFrame frame{};frame.tick=123;frame.head.orientationValid=true;frame.head.rotation[0]=1;
    first.Publish(frame,true,0,"test");assert(first.shared->connected&&first.shared->frame.tick==123&&!(Atomic(first.shared->sequence)&1));
    first.shared->magic=0;
    {TrackingPublisher invalid;assert(!invalid.Open(gamePid)&&!invalid.Owned());}
    assert(Atomic(first.shared->hostPid)==static_cast<LONG>(GetCurrentProcessId()));first.shared->magic=HandsIPC::Magic;
    InterlockedExchange(&first.shared->hostPid,4); // A live/inaccessible owner may never be stolen.
    {TrackingPublisher blocked;assert(!blocked.Open(gamePid)&&!blocked.Owned());}
    assert(Atomic(first.shared->hostPid)==4);InterlockedExchange(&first.shared->hostPid,GetCurrentProcessId());
}
void InputTests(){
    OpenXRRenderer renderer;renderer.configured=true;renderer.running=true;renderer.state=XR_SESSION_STATE_FOCUSED;renderer.displayTime=1000000000;
    renderer.view=reinterpret_cast<XrSpace>(1);renderer.actions.spaces[0]=reinterpret_cast<XrSpace>(2);renderer.actions.spaces[1]=reinterpret_cast<XrSpace>(3);
    renderer.actions.aimPose=reinterpret_cast<XrAction>(7);renderer.actions.hand[0]=10;renderer.actions.hand[1]=11;
    renderer.actions.aimSpaces[0]=reinterpret_cast<XrSpace>(4);renderer.actions.aimSpaces[1]=reinterpret_cast<XrSpace>(5);
    renderer.api.LocateSpace=Locate;renderer.api.SyncActions=Sync;renderer.api.GetActionStatePose=PoseState;
    renderer.api.GetActionStateFloat=FloatState;renderer.api.GetActionStateBoolean=BoolState;renderer.api.GetActionStateVector2f=VectorState;
    renderer.Sample();assert(renderer.tracking.head.orientationValid&&renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[1].inputValid);
    assert(aimLocates==2&&std::fabs(renderer.tracking.hands[0].pose.rotation[2]-1)<1e-5f&&std::fabs(renderer.tracking.hands[1].pose.rotation[2]+1)<1e-5f);
    assert(renderer.tracking.hands[0].trigger==1&&renderer.tracking.hands[0].stick[0]==1&&renderer.tracking.hands[1].stick[1]==-1);
    renderer.state=XR_SESSION_STATE_VISIBLE;renderer.Sample();assert(renderer.tracking.head.orientationValid&&renderer.tracking.hands[0].pose.positionValid);
    assert(!renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[0].trigger==0&&renderer.tracking.hands[0].buttons==0);
    renderer.state=XR_SESSION_STATE_FOCUSED;handPosition=false;renderer.Sample();
    assert(renderer.tracking.head.positionValid&&!renderer.tracking.hands[0].pose.orientationValid&&
        renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[0].grip==1);
    floatInput=0;renderer.Sample();
    assert(!renderer.tracking.hands[0].pose.positionValid&&renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[0].grip==0);
    floatActive=false;renderer.Sample();assert(!renderer.tracking.hands[0].inputValid);
    floatActive=true;floatInput=1.7f;
    handPosition=true;syncResult=XR_SESSION_NOT_FOCUSED;renderer.Sample();assert(renderer.tracking.head.orientationValid&&!renderer.tracking.hands[0].inputValid);
    syncResult=XR_SUCCESS;
    renderer.Sample();assert(renderer.tracking.head.rotation[0]==1&&renderer.tracking.head.rotation[4]==1&&renderer.tracking.head.rotation[8]==1);
    assert(renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[1].inputValid);
    assert(renderer.tracking.hands[0].pose.position[0]==.2f&&renderer.tracking.hands[0].pose.position[1]==1.7f&&renderer.tracking.hands[0].pose.position[2]==-.3f);
    assert(std::fabs(renderer.tracking.hands[0].pose.rotation[2]-1)<1e-5f&&std::fabs(renderer.tracking.hands[1].pose.rotation[2]+1)<1e-5f);
    aimActive[0]=false;renderer.Sample();assert(!renderer.tracking.hands[0].pose.orientationValid&&renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[1].inputValid);
    aimActive[0]=true;aimOrientation=false;renderer.Sample();assert(!renderer.tracking.hands[0].pose.orientationValid&&renderer.tracking.hands[1].inputValid);
    aimOrientation=true;const auto previousAimLocates=aimLocates;renderer.Sample();
    assert(renderer.tracking.hands[0].inputValid&&renderer.tracking.hands[1].inputValid&&aimLocates==previousAimLocates+2);
    renderer.view=XR_NULL_HANDLE;renderer.actions.spaces[0]=renderer.actions.spaces[1]=XR_NULL_HANDLE;renderer.actions.aimSpaces[0]=renderer.actions.aimSpaces[1]=XR_NULL_HANDLE;
}
} // namespace
int main(){PairSettingsTests();ReferenceSpaceTests();AudioEndpointTests();WgcLifecycleTests();PoseTests();ControllerBasisTests();ActionBindingTests();FrameTests();CompletedScenePairTests();PairReaderTests();GPUScenePreviewTests();GPUInFlightPairTest();ReaderTests();MonoReaderTests();MonoLeaseReleaseTests();LifecycleTests();RecordingReadbackTests();UploadReuseTests();UploadFixture::SrgbFormatTests();PublisherTests();InputTests();std::puts("OpenXR shared pair policy/configuration, stable cross-eye reads, LOCAL/VIEW origins, omitted-mono GPU leases, conversion, controller basis, retained-image uploads, recording readback, colour formats, resizing, cache epochs, input focus and exclusive IPC tests passed.");return 0;}
