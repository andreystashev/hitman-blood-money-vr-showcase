#include "hands_tracking.hpp"
#include "../../src/meta_runtime.hpp"
#include "hands_ovr_frame.hpp"
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <new>
#define OVR_CAPI_NO_UTILS
#include <OVR_CAPI.h>

static_assert(sizeof(void*) == 4, "Meta Touch tracking must be compiled for x86");
static_assert(sizeof(ovrInitParams) == 24, "Unexpected x86 LibOVR init ABI");
static_assert(sizeof(ovrPoseStatef) == 88, "Unexpected LibOVR pose ABI");
static_assert(sizeof(ovrTrackingState) == 312, "Unexpected LibOVR tracking ABI");
static_assert(offsetof(ovrTrackingState, HandPoses) == 96, "Unexpected hand pose offset");
static_assert(offsetof(ovrTrackingState, HandStatusFlags) == 272, "Unexpected hand flags offset");
static_assert(offsetof(ovrInputState, ControllerType) == 48, "Unexpected controller input ABI");

namespace Hands {
namespace {

// SDK 1.10 predates ovrInit_Invisible. The installed runtime supports this
// value; it is also used by the existing camera prototype's MetaTracker.
constexpr unsigned int kInvisible = 0x10;
constexpr int kLoadFailed = -91001;
constexpr int kExportMissing = -91002;
constexpr int kInvalidPose = -91003;
constexpr int kInvalidInput = -91004;
constexpr int kNotConnected = -91005;

template<class T>
bool Resolve(HMODULE module, const char* name, T& function) {
    function = reinterpret_cast<T>(GetProcAddress(module, name));
    return function != nullptr;
}

} // namespace

struct Tracker::Impl {
    HMODULE module = nullptr;
    ovrSession session = nullptr;
    bool initialized = false;
    int error = kNotConnected;
    char text[512] = "Meta Touch tracker not connected.";
    TrackingDiagnostics diagnostics{};
    decltype(&ovr_Initialize) initialize = nullptr;
    decltype(&ovr_Shutdown) shutdown = nullptr;
    decltype(&ovr_Create) create = nullptr;
    decltype(&ovr_Destroy) destroy = nullptr;
    decltype(&ovr_GetTrackingState) tracking = nullptr;
    decltype(&ovr_GetInputState) input = nullptr;
    decltype(&ovr_GetConnectedControllerTypes) controllers = nullptr;
    decltype(&ovr_GetTimeInSeconds) time = nullptr;
    decltype(&ovr_GetSessionStatus) status = nullptr;
    decltype(&ovr_SetTrackingOriginType) setOrigin = nullptr;
    decltype(&ovr_GetLastErrorInfo) lastError = nullptr;

    void SetError(int code, const char* message) {
        error = code;
        std::snprintf(text, sizeof(text), "%s", message);
    }

    void ApiError(ovrResult result, const char* operation) {
        ovrErrorInfo info{};
        if (lastError) lastError(&info);
        error = result;
        std::snprintf(text, sizeof(text), "%s failed (%d): %.420s", operation, result, info.ErrorString);
    }

    void Close() {
        if (session && destroy) destroy(session);
        session = nullptr;
        if (initialized && shutdown) shutdown();
        initialized = false;
        if (module) FreeLibrary(module);
        module = nullptr;
        initialize = nullptr; shutdown = nullptr; create = nullptr; destroy = nullptr;
        tracking = nullptr; input = nullptr; controllers = nullptr; time = nullptr; status = nullptr;
        setOrigin = nullptr; lastError = nullptr;
    }
};

Tracker::Tracker() : impl_(new(std::nothrow) Impl) {}
Tracker::~Tracker() { Disconnect(); delete impl_; }

bool Tracker::Connect() {
    if (!impl_) return false;
    if (impl_->session) return true;
    impl_->Close();
    impl_->diagnostics = {};
    const auto runtime = MetaRuntime::Load();impl_->module = runtime.module;
    if (!impl_->module) {
        impl_->SetError(kLoadFailed, runtime.message.c_str());
        return false;
    }

    const char* missing = nullptr;
#define HANDS_RESOLVE(member, name) if (!missing && !Resolve(impl_->module, name, impl_->member)) missing = name
    HANDS_RESOLVE(initialize, "ovr_Initialize");
    HANDS_RESOLVE(shutdown, "ovr_Shutdown");
    HANDS_RESOLVE(create, "ovr_Create");
    HANDS_RESOLVE(destroy, "ovr_Destroy");
    HANDS_RESOLVE(tracking, "ovr_GetTrackingState");
    HANDS_RESOLVE(input, "ovr_GetInputState");
    HANDS_RESOLVE(controllers, "ovr_GetConnectedControllerTypes");
    HANDS_RESOLVE(time, "ovr_GetTimeInSeconds");
    HANDS_RESOLVE(status, "ovr_GetSessionStatus");
    HANDS_RESOLVE(setOrigin, "ovr_SetTrackingOriginType");
    HANDS_RESOLVE(lastError, "ovr_GetLastErrorInfo");
#undef HANDS_RESOLVE
    if (missing) {
        char message[160];
        std::snprintf(message, sizeof(message), "Installed Meta runtime is missing export %s.", missing);
        impl_->SetError(kExportMissing, message);
        impl_->Close();
        return false;
    }

    ovrInitParams params{};
    params.Flags = ovrInit_RequestVersion | kInvisible;
    params.RequestedMinorVersion = OVR_MINOR_VERSION;
    params.ConnectionTimeoutMS = 2000;
    ovrResult result = impl_->initialize(&params);
    if (OVR_FAILURE(result)) {
        impl_->ApiError(result, "ovr_Initialize"); impl_->Close(); return false;
    }
    impl_->initialized = true;
    ovrGraphicsLuid luid{};
    result = impl_->create(&impl_->session, &luid);
    if (OVR_FAILURE(result)) {
        impl_->ApiError(result, "ovr_Create"); impl_->Close(); return false;
    }
    // Match the camera and compositor floor origin. No recenter
    // is requested, so this probe does not reset another application's origin.
    result = impl_->setOrigin(impl_->session, ovrTrackingOrigin_FloorLevel);
    if (OVR_FAILURE(result)) {
        impl_->ApiError(result, "ovr_SetTrackingOriginType"); impl_->Close(); return false;
    }
    impl_->SetError(0, "Meta Touch tracking connected; no headset image submitted.");
    return true;
}

bool Tracker::Sample(TrackingFrame& out) {
    out = {};
    out.tick = GetTickCount();
    if (impl_) {
        impl_->diagnostics = {};
        impl_->diagnostics.source = TrackingSource::InvisibleSession;
        impl_->diagnostics.tick = out.tick;
    }
    if (!impl_ || !impl_->session) {
        if (impl_) impl_->SetError(kNotConnected, "Meta Touch tracker not connected.");
        return false;
    }

    // SDK 1.10 exposes the stable leading fields. Reserve trailing storage for
    // newer installed runtimes, as in the camera prototype's MetaTracker.
    struct StatusStorage { ovrSessionStatus value; unsigned char reserved[64]; } sessionStatus{};
    ovrResult result = impl_->status(impl_->session, &sessionStatus.value);
    if (OVR_FAILURE(result)) {
        impl_->ApiError(result, "ovr_GetSessionStatus"); impl_->Close(); return false;
    }
    out.present = sessionStatus.value.HmdPresent != 0;
    out.mounted = sessionStatus.value.HmdMounted != 0;
    impl_->diagnostics.visible = sessionStatus.value.IsVisible != 0;
    if (sessionStatus.value.DisplayLost || sessionStatus.value.ShouldQuit) {
        impl_->SetError(ovrError_InvalidSession, sessionStatus.value.DisplayLost
            ? "Meta Link display lost; reconnect the tracker."
            : "Meta Link requested session shutdown; reconnect the tracker.");
        impl_->Close();
        return false;
    }
    if (!out.present) {
        impl_->SetError(ovrError_NoHmd, "Meta headset absent; connect Quest Link.");
        return false;
    }

    const double now = impl_->time();
    if (!std::isfinite(now) || now < 0) {
        impl_->SetError(kInvalidPose, "Meta runtime returned an invalid tracking timestamp.");
        return false;
    }
    const ovrTrackingState state = impl_->tracking(impl_->session, now, ovrFalse);
    const auto resultFrame = HandsOVR::ReadFrame(impl_->session, state, sessionStatus.value,
        impl_->input, impl_->controllers, out.tick, TrackingSource::InvisibleSession,
        out, impl_->diagnostics);
    if (resultFrame == HandsOVR::FrameResult::InvalidHead) {
        impl_->SetError(kInvalidPose, "Meta headset orientation unavailable or invalid; frame cleared.");
        return false;
    }
    if (resultFrame == HandsOVR::FrameResult::NoHands) {
        char message[256];
        std::snprintf(message, sizeof(message),
            "Invisible session has no fully tracked Touch hands (visible=%d controllers=0x%x flags=0x%x/0x%x input=%d/%d). Wake both Touch controllers; compositor-session relay is preferred.",
            impl_->diagnostics.visible, impl_->diagnostics.connectedControllers,
            impl_->diagnostics.handStatus[0], impl_->diagnostics.handStatus[1],
            impl_->diagnostics.inputResults[0], impl_->diagnostics.inputResults[1]);
        impl_->SetError(kInvalidPose, message);
        return false;
    }
    if (resultFrame == HandsOVR::FrameResult::InvalidInput) {
        impl_->SetError(kInvalidInput, "Touch input absent or outside normalized ranges; affected inputs cleared.");
    } else {
        impl_->SetError(0, resultFrame == HandsOVR::FrameResult::Complete ? "Both Touch hands tracked." : "One Touch hand tracked; the other hand is cleared.");
    }
    return true;
}

void Tracker::Disconnect() {
    if (!impl_) return;
    impl_->Close();
    impl_->SetError(kNotConnected, "Meta Touch tracker disconnected.");
}
bool Tracker::Connected() const { return impl_ && impl_->session; }
int Tracker::ErrorCode() const { return impl_ ? impl_->error : ovrError_MemoryAllocationFailure; }
const char* Tracker::ErrorText() const { return impl_ ? impl_->text : "Cannot allocate Meta Touch tracker."; }
const TrackingDiagnostics& Tracker::Diagnostics() const {
    static const TrackingDiagnostics empty{};
    return impl_ ? impl_->diagnostics : empty;
}

} // namespace Hands
