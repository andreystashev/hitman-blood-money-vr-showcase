#pragma once
#include "hands_tracking.hpp"
#include <cmath>
#define OVR_CAPI_NO_UTILS
#include <OVR_CAPI.h>

// Shared decoder for the x86 invisible probe and x64 compositor owner. This
// code only reads a supplied session; it never initializes/shuts down LibOVR,
// changes tracking origin, recenters or submits an image.
namespace HandsOVR {

enum class FrameResult { Complete, OneHand, InvalidHead, NoHands, InvalidInput };

inline bool ValidScalar(float value, float minimum, float maximum) {
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

inline bool ConvertPose(const ovrPoseStatef& source, unsigned int flags, DWORD tick,
                        bool requirePosition, Hands::Pose& destination) {
    destination = {};
    const bool orientationTracked = (flags & ovrStatus_OrientationTracked) != 0;
    const bool positionTracked = (flags & ovrStatus_PositionTracked) != 0;
    if (!orientationTracked || (requirePosition && !positionTracked)) return false;
    const auto& q = source.ThePose.Orientation;
    const auto& p = source.ThePose.Position;
    const float norm = q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w;
    if (!ValidScalar(norm, 0.9f, 1.1f) || !std::isfinite(source.TimeInSeconds) ||
        source.TimeInSeconds < 0 || (positionTracked &&
        (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)))) return false;
    const float scale = 1.0f / std::sqrt(norm);
    const float x=q.x*scale, y=q.y*scale, z=q.z*scale, w=q.w*scale;
    float* r=destination.rotation;
    r[0]=1-2*(y*y+z*z); r[1]=2*(x*y-z*w); r[2]=2*(x*z+y*w);
    r[3]=2*(x*y+z*w); r[4]=1-2*(x*x+z*z); r[5]=2*(y*z-x*w);
    r[6]=2*(x*z-y*w); r[7]=2*(y*z+x*w); r[8]=1-2*(x*x+y*y);
    if (positionTracked) {
        destination.position[0]=p.x; destination.position[1]=p.y; destination.position[2]=p.z;
    }
    destination.sensorTime=source.TimeInSeconds;
    destination.tick=tick;
    destination.orientationValid=true;
    destination.positionValid=positionTracked;
    return true;
}

inline bool ValidInput(const ovrInputState& input, int hand) {
    return std::isfinite(input.TimeInSeconds) && input.TimeInSeconds >= 0 &&
        ValidScalar(input.IndexTrigger[hand], 0, 1) &&
        ValidScalar(input.HandTrigger[hand], 0, 1) &&
        ValidScalar(input.Thumbstick[hand].x, -1, 1) &&
        ValidScalar(input.Thumbstick[hand].y, -1, 1);
}

inline FrameResult ReadFrame(ovrSession session, const ovrTrackingState& state,
        const ovrSessionStatus& status, decltype(&ovr_GetInputState) getInput,
        decltype(&ovr_GetConnectedControllerTypes) getControllers, DWORD tick,
        Hands::TrackingSource source, Hands::TrackingFrame& frame,
        Hands::TrackingDiagnostics& diagnostics) {
    frame={}; diagnostics={};
    frame.tick=tick; frame.present=status.HmdPresent!=0; frame.mounted=status.HmdMounted!=0;
    diagnostics.source=source; diagnostics.tick=tick; diagnostics.visible=status.IsVisible!=0;
    diagnostics.headStatus=state.StatusFlags;
    diagnostics.handStatus[0]=state.HandStatusFlags[0];
    diagnostics.handStatus[1]=state.HandStatusFlags[1];
    if (getControllers) diagnostics.connectedControllers=getControllers(session);
    const bool headValid=ConvertPose(state.HeadPose, state.StatusFlags, tick, false, frame.head);
    unsigned tracked=0;
    for (int hand=Hands::Left; hand<=Hands::Right; ++hand) {
        if (ConvertPose(state.HandPoses[hand], state.HandStatusFlags[hand], tick,
                        true, frame.hands[hand].pose)) ++tracked;
    }

    // Query each hand separately, even with no valid pose: the raw result tells
    // us if the runtime can see its inputs. Never expose held input for a lost
    // pose, a failed API call, or a different controller type.
    bool invalidInput=false;
    for (int hand=Hands::Left; hand<=Hands::Right; ++hand) {
        struct InputStorage { ovrInputState value; unsigned char reserved[128]; } input{};
        const auto controller=hand==Hands::Left?ovrControllerType_LTouch:ovrControllerType_RTouch;
        const ovrResult result=getInput?getInput(session,controller,&input.value):ovrError_Unsupported;
        diagnostics.inputResults[hand]=result;
        diagnostics.inputControllerTypes[hand]=static_cast<uint32_t>(input.value.ControllerType);
        auto& output=frame.hands[hand];
        if (!output.pose.orientationValid || !output.pose.positionValid) continue;
        // DeviceUnavailable is a positive success-status code (1002), not an
        // OVR_FAILURE. Only a fresh ovrSuccess input packet is usable here.
        if (result != ovrSuccess ||
            !(static_cast<uint32_t>(input.value.ControllerType)&static_cast<uint32_t>(controller)) ||
            !ValidInput(input.value,hand)) { invalidInput=true; continue; }
        output.trigger=input.value.IndexTrigger[hand]; output.grip=input.value.HandTrigger[hand];
        output.stick[0]=input.value.Thumbstick[hand].x; output.stick[1]=input.value.Thumbstick[hand].y;
        output.buttons=input.value.Buttons&(hand==Hands::Left?ovrButton_LMask:ovrButton_RMask);
        output.touches=input.value.Touches&(hand==Hands::Left?
            (ovrTouch_LButtonMask|ovrTouch_LPoseMask):(ovrTouch_RButtonMask|ovrTouch_RPoseMask));
        output.inputValid=true;
    }
    if (!frame.present || !headValid) {
        frame.head={}; frame.hands[0]={}; frame.hands[1]={};
        return FrameResult::InvalidHead;
    }
    if (!tracked) return FrameResult::NoHands;
    if (invalidInput) return FrameResult::InvalidInput;
    return tracked==2?FrameResult::Complete:FrameResult::OneHand;
}

} // namespace HandsOVR
