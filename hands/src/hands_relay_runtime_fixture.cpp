#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>
#define OVR_DLL_BUILD
#define OVR_CAPI_NO_UTILS
#include <OVR_CAPI.h>

// Deliberately implements only read-only APIs. Any attempt to initialize,
// create, submit, destroy or shut down a session fails to resolve in this fake.
namespace {
volatile LONG mode = 0;
constexpr ULONG_PTR kSession = 0x47;
bool ValidSession(ovrSession session) { return reinterpret_cast<ULONG_PTR>(session) == kSession; }
}

extern "C" __declspec(dllexport) void FixtureMode(int value) { InterlockedExchange(&mode, value); }

OVR_PUBLIC_FUNCTION(ovrResult) ovr_GetSessionStatus(ovrSession session, ovrSessionStatus* status) {
    if (!ValidSession(session) || !status) return ovrError_InvalidSession;
    *status = {};
    status->HmdPresent = ovrTrue;
    status->HmdMounted = InterlockedCompareExchange(&mode, 0, 0) != 6;
    status->IsVisible = InterlockedCompareExchange(&mode, 0, 0) != 4;
    status->DisplayLost = InterlockedCompareExchange(&mode, 0, 0) == 5;
    return ovrSuccess;
}

OVR_PUBLIC_FUNCTION(ovrTrackingState) ovr_GetTrackingState(ovrSession session, double, ovrBool) {
    ovrTrackingState state{};
    if (!ValidSession(session)) return state;
    const LONG selected = InterlockedCompareExchange(&mode, 0, 0);
    state.StatusFlags = ovrStatus_OrientationTracked | ovrStatus_PositionTracked;
    state.HeadPose.ThePose.Orientation.w = 1;
    state.HeadPose.ThePose.Position.y = 1.6f;
    state.HeadPose.TimeInSeconds = 47;
    for (int hand = 0; hand < 2; ++hand) {
        state.HandPoses[hand].ThePose.Orientation.w = 1;
        state.HandPoses[hand].ThePose.Position = {hand ? .25f : -.25f, 1.2f, -.4f};
        state.HandPoses[hand].TimeInSeconds = 47;
        state.HandStatusFlags[hand] = selected == 1 || (selected == 2 && hand == 0)
            ? 0 : ovrStatus_OrientationTracked | ovrStatus_PositionTracked;
    }
    return state;
}

OVR_PUBLIC_FUNCTION(double) ovr_GetTimeInSeconds() { return 47; }

OVR_PUBLIC_FUNCTION(ovrResult) ovr_GetInputState(ovrSession session,
        ovrControllerType controller, ovrInputState* input) {
    if (!ValidSession(session) || !input) return ovrError_InvalidSession;
    *input = {};
    input->TimeInSeconds = 47;
    input->ControllerType = controller;
    input->IndexTrigger[0] = .75f; input->IndexTrigger[1] = .5f;
    input->HandTrigger[0] = .25f; input->HandTrigger[1] = .6f;
    input->Buttons = ovrButton_X | ovrButton_A;
    // Valid-looking stale data must be dropped on this positive SDK result.
    return InterlockedCompareExchange(&mode, 0, 0) == 3 ? ovrSuccess_DeviceUnavailable : ovrSuccess;
}

OVR_PUBLIC_FUNCTION(unsigned int) ovr_GetConnectedControllerTypes(ovrSession session) {
    return ValidSession(session) ? ovrControllerType_Touch : ovrControllerType_None;
}
