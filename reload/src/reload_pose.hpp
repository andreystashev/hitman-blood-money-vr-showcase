#pragma once

#include "reload_logic.hpp"

// Physical Touch pose mapping independent of animation and skeletal IK.
// This module neither reads memory nor owns tracking, calibration or input.
namespace ReloadPose {

struct Input {
    // Native human forward/up/right ROWS, as exposed by ReloadGame::bodyWorld.
    // Glacier's frame may have determinant -1; Meta rotations must be proper.
    float bodyBasis[9]{0,0,1, 0,1,0, 1,0,0};
    // Proper row-major rotation acting on column vectors. Shared camera/head
    // calibration maps Link tracking space into the character's body frame.
    float neutralHeadRotation[9]{1,0,0, 0,1,0, 0,0,1};
    float headWorld[3]{};                 // Native game units.
    float currentHeadPosition[3]{};       // Link tracking space, metres.
    float controllerPosition[3]{};        // Same Link tracking space, metres.
    float controllerRotation[9]{1,0,0, 0,1,0, 0,0,1};
    float unitsPerMeter=100;
    float maxReachMeters=1.25f;
    float headOffsetUp=0, headOffsetForward=0; // Metres in body up/forward.
    // Physical Touch local X/Y/Z, never animated wrist rows:
    // 0: forward +X/up +Y; 1: forward +Y/up -Z; 2: forward +Z/up +Y.
    unsigned magazineAxis=1;
};

// Output is world space in METRES. Position is radially limited relative to
// the physical head before mapping, matching Hands' MaxReachFromHead policy.
// Invalid input returns false and leaves the caller's output unchanged.
bool Map(const Input& input, ReloadLogic::Pose& output);

} // namespace ReloadPose
