#include "hands_ovr_frame.hpp"
#include "hands_ipc.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

namespace {
ovrInputState input[2]{};
ovrResult inputResult[2]{};
unsigned inputCalls[2]{};
unsigned controllers=ovrControllerType_Touch;

ovrResult OVR_CDECL GetInput(ovrSession, ovrControllerType type, ovrInputState* out) {
    assert(type==ovrControllerType_LTouch || type==ovrControllerType_RTouch);
    const int hand=type==ovrControllerType_LTouch?Hands::Left:Hands::Right;
    ++inputCalls[hand]; *out=input[hand]; return inputResult[hand];
}
unsigned int OVR_CDECL GetControllers(ovrSession) { return controllers; }

void Reset(ovrTrackingState& tracking, ovrSessionStatus& status) {
    tracking={}; status={};
    status.IsVisible=status.HmdPresent=status.HmdMounted=ovrTrue;
    tracking.StatusFlags=ovrStatus_OrientationTracked|ovrStatus_PositionTracked;
    tracking.HeadPose.ThePose.Orientation.w=1;
    tracking.HeadPose.TimeInSeconds=12;
    for (int hand=0;hand<2;++hand) {
        tracking.HandStatusFlags[hand]=ovrStatus_OrientationTracked|ovrStatus_PositionTracked;
        tracking.HandPoses[hand].ThePose.Orientation.w=1;
        tracking.HandPoses[hand].ThePose.Position={hand?0.2f:-0.2f,-0.4f,-0.5f};
        tracking.HandPoses[hand].TimeInSeconds=12;
        input[hand]={};input[hand].TimeInSeconds=12;
        input[hand].ControllerType=hand?ovrControllerType_RTouch:ovrControllerType_LTouch;
        input[hand].IndexTrigger[hand]=0.7f;
        input[hand].HandTrigger[hand]=0.6f;
        input[hand].Thumbstick[hand]={0.2f,-0.3f};
        input[hand].Buttons=ovrButton_A|ovrButton_X;
        input[hand].Touches=ovrTouch_A|ovrTouch_X;
        inputResult[hand]=ovrSuccess;inputCalls[hand]=0;
    }
    controllers=ovrControllerType_Touch;
}

HandsOVR::FrameResult Read(const ovrTrackingState& tracking,const ovrSessionStatus& status,
        Hands::TrackingFrame& frame,Hands::TrackingDiagnostics& diagnostics) {
    return HandsOVR::ReadFrame(nullptr,tracking,status,GetInput,GetControllers,100,
        Hands::TrackingSource::CompositorSession,frame,diagnostics);
}
}

int main() {
    ovrTrackingState tracking{};ovrSessionStatus status{};
    Hands::TrackingFrame frame{};Hands::TrackingDiagnostics diagnostics{};
    Reset(tracking,status);
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::Complete);
    assert(frame.head.orientationValid&&frame.head.positionValid);
    assert(frame.hands[0].inputValid&&frame.hands[1].inputValid);
    assert(frame.hands[0].buttons==ovrButton_X&&frame.hands[1].buttons==ovrButton_A);
    assert(frame.hands[0].touches==ovrTouch_X&&frame.hands[1].touches==ovrTouch_A);
    assert(diagnostics.source==Hands::TrackingSource::CompositorSession&&diagnostics.visible);
    assert(inputCalls[0]==1&&inputCalls[1]==1);

    // Head position tracking must not decide controller 6DOF validity.
    tracking.StatusFlags=ovrStatus_OrientationTracked;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::Complete);
    assert(!frame.head.positionValid&&frame.hands[0].pose.positionValid&&frame.hands[1].pose.positionValid);

    // A lost hand clears only that hand; its last held trigger cannot leak.
    tracking.HandStatusFlags[0]=ovrStatus_OrientationTracked;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::OneHand);
    assert(!frame.hands[0].pose.orientationValid&&!frame.hands[0].inputValid&&frame.hands[0].trigger==0);
    assert(frame.hands[1].inputValid);

    // Missing Touch devices return DeviceUnavailable and no hand flags. Keep a valid
    // head plus diagnostics, and still query both inputs for the actual cause.
    Reset(tracking,status);status.IsVisible=ovrFalse;
    tracking.HandStatusFlags[0]=tracking.HandStatusFlags[1]=0;
    inputResult[0]=inputResult[1]=ovrSuccess_DeviceUnavailable;
    input[0].ControllerType=input[1].ControllerType=ovrControllerType_None;
    controllers=0x3000;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::NoHands);
    assert(frame.head.orientationValid&&!frame.hands[0].inputValid&&!frame.hands[1].inputValid);
    assert(diagnostics.headStatus!=0&&diagnostics.handStatus[0]==0&&diagnostics.handStatus[1]==0);
    assert(diagnostics.connectedControllers==0x3000&&!diagnostics.visible);
    assert(diagnostics.inputResults[0]==ovrSuccess_DeviceUnavailable&&inputCalls[0]==1&&inputCalls[1]==1);

    // Input failure should preserve usable pose, while clearing held inputs.
    Reset(tracking,status);inputResult[0]=ovrError_InvalidSession;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::InvalidInput);
    assert(frame.hands[0].pose.positionValid&&!frame.hands[0].inputValid&&frame.hands[0].trigger==0);
    assert(frame.hands[1].inputValid);

    // Positive DeviceUnavailable is not a valid input packet, even if the
    // runtime left apparently normal analogue fields in its output buffer.
    Reset(tracking,status);inputResult[0]=ovrSuccess_DeviceUnavailable;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::InvalidInput);
    assert(frame.hands[0].pose.positionValid&&!frame.hands[0].inputValid&&frame.hands[0].trigger==0);

    Reset(tracking,status);input[1].IndexTrigger[1]=std::numeric_limits<float>::quiet_NaN();
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::InvalidInput);
    assert(frame.hands[1].pose.positionValid&&!frame.hands[1].inputValid);

    Reset(tracking,status);tracking.HandPoses[0].ThePose.Orientation.w=0;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::OneHand);
    assert(!frame.hands[0].pose.orientationValid&&!frame.hands[0].inputValid);

    Reset(tracking,status);tracking.StatusFlags=0;
    assert(Read(tracking,status,frame,diagnostics)==HandsOVR::FrameResult::InvalidHead);
    assert(!frame.head.orientationValid&&!frame.hands[0].inputValid&&!frame.hands[1].inputValid);
    assert(diagnostics.handStatus[0]!=0);

    // Decoder remains usable across x86/x64, with the deployed IPC layout.
    static_assert(sizeof(HandsIPC::SharedTracking)==832,"Hands IPC ABI changed");
    std::puts("Hands runtime decoder tests passed.");
}
