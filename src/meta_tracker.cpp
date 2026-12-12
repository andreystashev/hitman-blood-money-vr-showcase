#include "meta_tracker.hpp"
#include "meta_runtime.hpp"
#include <windows.h>
#include <cstddef>
#include <cstdio>
#include <new>
#define OVR_CAPI_NO_UTILS
#include <OVR_CAPI.h>

static_assert(sizeof(void*)==4,"Meta camera tracking must be compiled for x86");
static_assert(sizeof(ovrInitParams)==24,"Unexpected x86 LibOVR init ABI");
static_assert(sizeof(ovrPoseStatef)==88,"Unexpected LibOVR pose ABI");
static_assert(sizeof(ovrTrackingState)==312,"Unexpected LibOVR tracking ABI");
static_assert(offsetof(ovrTrackingState,StatusFlags)==88,"Unexpected tracking flags offset");
static_assert(offsetof(ovrTrackingState,HandPoses)==96,"Unexpected hand pose offset");

namespace {
// LibOVR's invisible initialization flag keeps the tracking probe from
// taking the compositor's application focus.
constexpr unsigned int kInvisible=0x10;
constexpr int kLoadFailed=-90001,kExportMissing=-90002,kInvalidPose=-90003;

template<class T> bool Resolve(HMODULE module,const char* name,T& function) {
    function=reinterpret_cast<T>(GetProcAddress(module,name));
    return function!=nullptr;
}
}

struct MetaTracker::Impl {
    HMODULE module=nullptr;
    ovrSession session=nullptr;
    bool initialized=false;
    int error=0;
    char text[512]="Meta Link not connected.";
    MetaSessionFlags flags{};
    decltype(&ovr_Initialize) initialize=nullptr;
    decltype(&ovr_Shutdown) shutdown=nullptr;
    decltype(&ovr_Create) create=nullptr;
    decltype(&ovr_Destroy) destroy=nullptr;
    decltype(&ovr_GetTrackingState) tracking=nullptr;
    decltype(&ovr_SetTrackingOriginType) setOrigin=nullptr;
    decltype(&ovr_GetTimeInSeconds) time=nullptr;
    decltype(&ovr_GetSessionStatus) status=nullptr;
    decltype(&ovr_GetLastErrorInfo) lastError=nullptr;

    void SetError(int code,const char* message) {
        error=code;
        std::snprintf(text,sizeof(text),"%s",message);
    }
    void ApiError(ovrResult result,const char* operation) {
        ovrErrorInfo info{};
        if(lastError)lastError(&info);
        error=result;
        std::snprintf(text,sizeof(text),"%s failed (%d): %.420s",operation,result,info.ErrorString);
    }
    void Close() {
        if(session&&destroy)destroy(session);
        session=nullptr;
        if(initialized&&shutdown)shutdown();
        initialized=false;
        if(module)FreeLibrary(module);
        module=nullptr;
        initialize=nullptr;shutdown=nullptr;create=nullptr;destroy=nullptr;
        tracking=nullptr;setOrigin=nullptr;time=nullptr;status=nullptr;lastError=nullptr;
    }
};

MetaTracker::MetaTracker():impl_(new(std::nothrow) Impl) {}
MetaTracker::~MetaTracker() {Disconnect();delete impl_;}

bool MetaTracker::Connect() {
    if(!impl_)return false;
    if(impl_->session)return true;
    impl_->Close();
    impl_->flags={};
    const auto runtime=MetaRuntime::Load();impl_->module=runtime.module;
    if(!impl_->module) {
        impl_->SetError(kLoadFailed,runtime.message.c_str());return false;
    }
    const char* missing=nullptr;
#define META_RESOLVE(member,name) if(!missing&&!Resolve(impl_->module,name,impl_->member))missing=name
    META_RESOLVE(initialize,"ovr_Initialize");
    META_RESOLVE(shutdown,"ovr_Shutdown");
    META_RESOLVE(create,"ovr_Create");
    META_RESOLVE(destroy,"ovr_Destroy");
    META_RESOLVE(tracking,"ovr_GetTrackingState");
    META_RESOLVE(setOrigin,"ovr_SetTrackingOriginType");
    META_RESOLVE(time,"ovr_GetTimeInSeconds");
    META_RESOLVE(status,"ovr_GetSessionStatus");
    META_RESOLVE(lastError,"ovr_GetLastErrorInfo");
#undef META_RESOLVE
    if(missing) {
        char message[160];std::snprintf(message,sizeof(message),"Installed Meta runtime is missing export %s.",missing);
        impl_->SetError(kExportMissing,message);impl_->Close();return false;
    }
    ovrInitParams params{};
    params.Flags=ovrInit_RequestVersion|kInvisible;
    params.RequestedMinorVersion=OVR_MINOR_VERSION;
    params.ConnectionTimeoutMS=2000;
    ovrResult result=impl_->initialize(&params);
    if(OVR_FAILURE(result)) {
        impl_->ApiError(result,"ovr_Initialize");impl_->Close();return false;
    }
    impl_->initialized=true;
    ovrGraphicsLuid luid{};
    result=impl_->create(&impl_->session,&luid);
    if(OVR_FAILURE(result)) {
        impl_->ApiError(result,"ovr_Create");impl_->Close();return false;
    }
    result=impl_->setOrigin(impl_->session,ovrTrackingOrigin_FloorLevel);
    if(OVR_FAILURE(result)) {
        impl_->ApiError(result,"ovr_SetTrackingOriginType(FloorLevel)");impl_->Close();return false;
    }
    impl_->SetError(0,runtime.message.c_str());
    return true;
}

bool MetaTracker::Sample(HeadPose& out) {
    out={};out.tick=GetTickCount();
    if(!impl_||!impl_->session)return false;
    // SDK 1.10 defines the six common leading status fields. Extra storage
    // prevents overwrites if a newer installed runtime also writes new fields.
    struct StatusStorage {ovrSessionStatus status;unsigned char reserved[64];} storage{};
    ovrResult result=impl_->status(impl_->session,&storage.status);
    if(OVR_FAILURE(result)) {
        impl_->ApiError(result,"ovr_GetSessionStatus");impl_->flags={};impl_->Close();return false;
    }
    auto& flags=impl_->flags;
    flags.present=storage.status.HmdPresent!=0;
    flags.mounted=storage.status.HmdMounted!=0;
    flags.visible=storage.status.IsVisible!=0;
    flags.displayLost=storage.status.DisplayLost!=0;
    flags.shouldQuit=storage.status.ShouldQuit!=0;
    flags.orientationTracked=false;flags.positionTracked=false;
    if(flags.displayLost||flags.shouldQuit) {
        impl_->SetError(ovrError_InvalidSession,flags.displayLost?"Meta Link display lost; waiting to reconnect.":"Meta Link requested session shutdown; waiting to reconnect.");
        impl_->Close();return false;
    }
    // The runtime's timestamp is independent of GetTickCount. No graphics
    // frame timing is needed for this initial unpredicted camera test.
    ovrTrackingState state=impl_->tracking(impl_->session,impl_->time(),ovrFalse);
    out.sensorTime=state.HeadPose.TimeInSeconds;
    flags.orientationTracked=(state.StatusFlags&ovrStatus_OrientationTracked)!=0;
    flags.positionTracked=(state.StatusFlags&ovrStatus_PositionTracked)!=0;
    if(!flags.present||!flags.orientationTracked||!flags.positionTracked) {
        impl_->SetError(flags.present?0:ovrError_NoHmd,flags.present?"Meta headset orientation unavailable; wear the headset and launch Quest Link.":"Meta headset absent; connect the USB cable and launch Quest Link inside the headset.");
        return false;
    }
    const auto& q=state.HeadPose.ThePose.Orientation;
    const auto& p=state.HeadPose.ThePose.Position;
    const float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    if(!std::isfinite(norm)||norm<0.9f||norm>1.1f||!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) {
        impl_->SetError(kInvalidPose,"Meta runtime returned a non-finite or non-unit headset pose.");return false;
    }
    const float scale=1.0f/std::sqrt(norm);
    const float x=q.x*scale,y=q.y*scale,z=q.z*scale,w=q.w*scale;
    // Standard quaternion-to-matrix conversion: right, up, back, matching
    // OpenVR's device-to-absolute tracking matrix used by the camera hook.
    out.r[0][0]=1-2*(y*y+z*z);out.r[0][1]=2*(x*y-z*w);out.r[0][2]=2*(x*z+y*w);
    out.r[1][0]=2*(x*y+z*w);out.r[1][1]=1-2*(x*x+z*z);out.r[1][2]=2*(y*z-x*w);
    out.r[2][0]=2*(x*z-y*w);out.r[2][1]=2*(y*z+x*w);out.r[2][2]=1-2*(x*x+y*y);
    if(flags.positionTracked){out.p[0]=p.x;out.p[1]=p.y;out.p[2]=p.z;}
    out.valid=true;
    impl_->SetError(0,"Meta headset orientation valid.");
    return true;
}

void MetaTracker::Disconnect() {if(impl_)impl_->Close();}
int MetaTracker::ErrorCode() const {return impl_?impl_->error:ovrError_MemoryAllocationFailure;}
const char* MetaTracker::ErrorText() const {return impl_?impl_->text:"Cannot allocate Meta tracker.";}
bool MetaTracker::Connected() const {return impl_&&impl_->session;}
const MetaSessionFlags& MetaTracker::Flags() const {
    static const MetaSessionFlags empty{};
    return impl_?impl_->flags:empty;
}
